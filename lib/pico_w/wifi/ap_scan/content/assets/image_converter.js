(() => {
    "use strict";

    const actFileSize = 772;
    const actColorCount = 7;
    const maxSourcePixels = 25_000_000;
    const deviceColors = new Set([
        "0,0,0",
        "0,0,255",
        "255,0,0",
        "0,255,0",
        "255,128,0",
        "255,255,0",
        "255,255,255"
    ]);

    function parseActPalette(buffer) {
        const bytes = buffer instanceof Uint8Array
            ? buffer
            : new Uint8Array(buffer);
        if (bytes.length !== actFileSize) {
            throw new Error("N-color.act must be the 772-byte Waveshare palette.");
        }

        const colorCount = (bytes[768] << 8) | bytes[769];
        const transparentIndex = (bytes[770] << 8) | bytes[771];
        if (colorCount !== actColorCount || transparentIndex !== 0xffff) {
            throw new Error("N-color.act must contain seven colors and no transparency.");
        }

        const palette = [];
        for (let index = 0; index < colorCount; index += 1) {
            const offset = index * 3;
            palette.push([
                bytes[offset],
                bytes[offset + 1],
                bytes[offset + 2]
            ]);
        }

        const colorKeys = palette.map((color) => color.join(","));
        if (new Set(colorKeys).size !== actColorCount ||
            colorKeys.some((key) => !deviceColors.has(key))) {
            throw new Error("N-color.act does not match the PhotoPainter seven-color palette.");
        }

        return Object.freeze(palette.map((color) => Object.freeze(color)));
    }

    async function fetchActPalette(url) {
        const response = await fetch(url, { cache: "no-store" });
        if (!response.ok) {
            throw new Error("Could not load N-color.act from the SD card (HTTP " +
                response.status + ").");
        }
        return parseActPalette(await response.arrayBuffer());
    }

    function loadImage(file) {
        return new Promise((resolve, reject) => {
            const objectUrl = URL.createObjectURL(file);
            const image = new Image();
            image.onload = () => {
                URL.revokeObjectURL(objectUrl);
                if (!image.naturalWidth || !image.naturalHeight ||
                    image.naturalWidth * image.naturalHeight > maxSourcePixels) {
                    reject(new Error(
                        "The image is too large to process in this browser (maximum 25 megapixels)."
                    ));
                    return;
                }
                resolve(image);
            };
            image.onerror = () => {
                URL.revokeObjectURL(objectUrl);
                reject(new Error("This browser could not decode the selected image."));
            };
            image.src = objectUrl;
        });
    }

    function getTargetSize(width, height, direction) {
        if (!["auto", "landscape", "portrait"].includes(direction)) {
            throw new Error("Choose a supported image orientation.");
        }
        const landscape = direction === "landscape" ||
            (direction === "auto" && width > height);
        return landscape
            ? { width: 800, height: 480 }
            : { width: 480, height: 800 };
    }

    function drawFittedImage(context, image, targetWidth, targetHeight, mode) {
        if (!["scale", "cut"].includes(mode)) {
            throw new Error("Choose a supported image fit mode.");
        }

        const scale = mode === "scale"
            ? Math.max(targetWidth / image.width, targetHeight / image.height)
            : Math.min(targetWidth / image.width, targetHeight / image.height);
        const resizedWidth = mode === "scale"
            ? Math.floor(image.width * scale)
            : Math.round(image.width * scale);
        const resizedHeight = mode === "scale"
            ? Math.floor(image.height * scale)
            : Math.round(image.height * scale);
        const left = Math.floor((targetWidth - resizedWidth) / 2);
        const top = Math.floor((targetHeight - resizedHeight) / 2);

        context.fillStyle = "#ffffff";
        context.fillRect(0, 0, targetWidth, targetHeight);
        context.imageSmoothingEnabled = true;
        context.imageSmoothingQuality = "high";
        context.drawImage(image, left, top, resizedWidth, resizedHeight);

        const bounds = {
            left: Math.max(0, left),
            top: Math.max(0, top),
            right: Math.min(targetWidth, left + resizedWidth),
            bottom: Math.min(targetHeight, top + resizedHeight)
        };
        return bounds;
    }

    function clamp(value, minimum, maximum) {
        return Math.max(minimum, Math.min(maximum, value));
    }

    function normalizeAdjustments(options) {
        const brightness = Number(options.brightness);
        const contrast = Number(options.contrast);
        const saturation = Number(options.saturation);
        if (!Number.isFinite(brightness) || !Number.isFinite(contrast) ||
            !Number.isFinite(saturation)) {
            throw new Error("Brightness, contrast, and saturation must be numeric.");
        }
        const contrastValue = clamp(contrast, -100, 100);
        return {
            brightnessOffset: clamp(brightness, -100, 100) * 2.55,
            contrastFactor:
                (259 * (contrastValue + 255)) /
                (255 * (259 - contrastValue)),
            saturationFactor: clamp(saturation, 0, 200) / 100
        };
    }

    function closestPaletteColor(red, green, blue, palette) {
        let bestColor = palette[0];
        let bestDistance = Infinity;
        for (const color of palette) {
            const redDistance = red - color[0];
            const greenDistance = green - color[1];
            const blueDistance = blue - color[2];
            const distance = redDistance * redDistance +
                greenDistance * greenDistance +
                blueDistance * blueDistance;
            if (distance < bestDistance) {
                bestDistance = distance;
                bestColor = color;
            }
        }
        return bestColor;
    }

    function convertRgbaToBmp(imageData, palette, options, bounds) {
        const { width, height, data } = imageData;
        if (!Number.isInteger(width) || !Number.isInteger(height) ||
            width <= 0 || height <= 0 || data.length !== width * height * 4) {
            throw new Error("The browser returned invalid image data.");
        }
        if (!Array.isArray(palette) || palette.length !== actColorCount) {
            throw new Error("A validated N-color.act palette is required.");
        }

        const adjustments = normalizeAdjustments(options);
        const useDither = options.dither === "floyd-steinberg";
        if (!useDither && options.dither !== "none") {
            throw new Error("Choose a supported dithering mode.");
        }
        const useSerpentine = useDither && options.serpentine === true;
        const currentErrors = useDither
            ? new Float32Array((width + 2) * 3)
            : null;
        const nextErrors = useDither
            ? new Float32Array((width + 2) * 3)
            : null;

        for (let y = 0; y < height; y += 1) {
            const reverse = useSerpentine && y % 2 === 1;
            for (let step = 0; step < width; step += 1) {
                const x = reverse ? width - 1 - step : step;
                const pixelOffset = (y * width + x) * 4;
                const errorOffset = (x + 1) * 3;
                const inImage = x >= bounds.left && x < bounds.right &&
                    y >= bounds.top && y < bounds.bottom;
                if (!inImage) {
                    data[pixelOffset] = 255;
                    data[pixelOffset + 1] = 255;
                    data[pixelOffset + 2] = 255;
                    data[pixelOffset + 3] = 255;
                    if (useDither) {
                        currentErrors[errorOffset] = 0;
                        currentErrors[errorOffset + 1] = 0;
                        currentErrors[errorOffset + 2] = 0;
                    }
                    continue;
                }

                let red = clamp(
                    (data[pixelOffset] - 127.5) * adjustments.contrastFactor +
                        127.5 + adjustments.brightnessOffset,
                    0,
                    255
                );
                let green = clamp(
                    (data[pixelOffset + 1] - 127.5) * adjustments.contrastFactor +
                        127.5 + adjustments.brightnessOffset,
                    0,
                    255
                );
                let blue = clamp(
                    (data[pixelOffset + 2] - 127.5) * adjustments.contrastFactor +
                        127.5 + adjustments.brightnessOffset,
                    0,
                    255
                );
                const luminance = red * 0.2126 + green * 0.7152 + blue * 0.0722;
                red = clamp(
                    luminance + (red - luminance) * adjustments.saturationFactor,
                    0,
                    255
                );
                green = clamp(
                    luminance + (green - luminance) * adjustments.saturationFactor,
                    0,
                    255
                );
                blue = clamp(
                    luminance + (blue - luminance) * adjustments.saturationFactor,
                    0,
                    255
                );
                if (useDither) {
                    red = clamp(red + currentErrors[errorOffset], 0, 255);
                    green = clamp(green + currentErrors[errorOffset + 1], 0, 255);
                    blue = clamp(blue + currentErrors[errorOffset + 2], 0, 255);
                }

                const color = closestPaletteColor(red, green, blue, palette);
                data[pixelOffset] = color[0];
                data[pixelOffset + 1] = color[1];
                data[pixelOffset + 2] = color[2];
                data[pixelOffset + 3] = 255;

                if (useDither) {
                    const redError = red - color[0];
                    const greenError = green - color[1];
                    const blueError = blue - color[2];
                    const forwardOffset = errorOffset + (reverse ? -3 : 3);
                    const backwardNextRowOffset = errorOffset + (reverse ? 3 : -3);

                    currentErrors[forwardOffset] += redError * 7 / 16;
                    currentErrors[forwardOffset + 1] += greenError * 7 / 16;
                    currentErrors[forwardOffset + 2] += blueError * 7 / 16;
                    nextErrors[backwardNextRowOffset] += redError * 3 / 16;
                    nextErrors[backwardNextRowOffset + 1] += greenError * 3 / 16;
                    nextErrors[backwardNextRowOffset + 2] += blueError * 3 / 16;
                    nextErrors[errorOffset] += redError * 5 / 16;
                    nextErrors[errorOffset + 1] += greenError * 5 / 16;
                    nextErrors[errorOffset + 2] += blueError * 5 / 16;
                    nextErrors[forwardOffset] += redError / 16;
                    nextErrors[forwardOffset + 1] += greenError / 16;
                    nextErrors[forwardOffset + 2] += blueError / 16;
                }
            }
            if (useDither) {
                currentErrors.set(nextErrors);
                nextErrors.fill(0);
            }
        }

        const rowStride = Math.ceil(width * 3 / 4) * 4;
        const pixelDataSize = rowStride * height;
        const bmp = new Uint8Array(54 + pixelDataSize);
        const header = new DataView(bmp.buffer);
        header.setUint16(0, 0x4d42, true);
        header.setUint32(2, bmp.length, true);
        header.setUint32(10, 54, true);
        header.setUint32(14, 40, true);
        header.setInt32(18, width, true);
        header.setInt32(22, height, true);
        header.setUint16(26, 1, true);
        header.setUint16(28, 24, true);
        header.setUint32(34, pixelDataSize, true);

        for (let fileY = 0; fileY < height; fileY += 1) {
            const sourceY = height - 1 - fileY;
            const rowOffset = 54 + fileY * rowStride;
            for (let x = 0; x < width; x += 1) {
                const sourceOffset = (sourceY * width + x) * 4;
                const targetOffset = rowOffset + x * 3;
                bmp[targetOffset] = data[sourceOffset + 2];
                bmp[targetOffset + 1] = data[sourceOffset + 1];
                bmp[targetOffset + 2] = data[sourceOffset];
            }
        }

        return bmp;
    }

    function validateBmp(input, palette) {
        const bytes = input instanceof Uint8Array
            ? input
            : new Uint8Array(input);
        if (bytes.length < 54) {
            throw new Error("BMP validation failed: file is shorter than its headers.");
        }

        const header = new DataView(
            bytes.buffer,
            bytes.byteOffset,
            bytes.byteLength
        );
        const width = header.getInt32(18, true);
        const height = header.getInt32(22, true);
        if (bytes[0] !== 0x42 || bytes[1] !== 0x4d ||
            header.getUint32(2, true) !== bytes.length ||
            header.getUint32(10, true) !== 54 ||
            header.getUint32(14, true) !== 40 ||
            header.getUint16(26, true) !== 1 ||
            header.getUint16(28, true) !== 24 ||
            header.getUint32(30, true) !== 0) {
            throw new Error("BMP validation failed: unsupported or malformed header.");
        }
        if (!((width === 800 && height === 480) ||
            (width === 480 && height === 800))) {
            throw new Error("BMP validation failed: dimensions must be 800×480 or 480×800.");
        }

        const rowStride = Math.ceil(width * 3 / 4) * 4;
        const pixelDataSize = rowStride * height;
        if (header.getUint32(34, true) !== pixelDataSize ||
            bytes.length !== 54 + pixelDataSize) {
            throw new Error("BMP validation failed: pixel data is truncated or has an invalid size.");
        }

        const paletteKeys = new Set(palette.map((color) =>
            (color[0] << 16) | (color[1] << 8) | color[2]
        ));
        for (let fileY = 0; fileY < height; fileY += 1) {
            const rowOffset = 54 + fileY * rowStride;
            for (let x = 0; x < width; x += 1) {
                const pixelOffset = rowOffset + x * 3;
                const colorKey = (bytes[pixelOffset + 2] << 16) |
                    (bytes[pixelOffset + 1] << 8) |
                    bytes[pixelOffset];
                if (!paletteKeys.has(colorKey)) {
                    throw new Error(
                        "BMP validation failed: pixel (" + x + ", " + fileY +
                        ") is not in N-color.act."
                    );
                }
            }
        }

        return {
            valid: true,
            width,
            height,
            bytes: bytes.length
        };
    }

    function convertImage(image, options, palette) {
        if (!image || !image.naturalWidth || !image.naturalHeight) {
            throw new Error("Load a valid image before converting.");
        }
        const target = getTargetSize(
            image.naturalWidth,
            image.naturalHeight,
            options.direction
        );
        const canvas = document.createElement("canvas");
        canvas.width = target.width;
        canvas.height = target.height;
        const context = canvas.getContext("2d", { willReadFrequently: true });
        if (!context) {
            throw new Error("This browser could not create an image conversion canvas.");
        }

        const bounds = drawFittedImage(
            context,
            image,
            target.width,
            target.height,
            options.mode
        );
        const imageData = context.getImageData(
            0,
            0,
            target.width,
            target.height
        );
        const bytes = convertRgbaToBmp(imageData, palette, options, bounds);
        const validation = validateBmp(bytes, palette);
        return {
            blob: new Blob([bytes], { type: "image/bmp" }),
            imageData,
            width: target.width,
            height: target.height,
            validation
        };
    }

    async function convertFile(file, options, palette) {
        const image = await loadImage(file);
        return convertImage(image, options, palette);
    }

    window.PhotoPainterImageConverter = Object.freeze({
        convertFile,
        convertImage,
        fetchActPalette,
        loadImage,
        parseActPalette,
        validateBmp
    });
})();
