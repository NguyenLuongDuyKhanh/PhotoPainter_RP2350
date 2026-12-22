const networkList = document.querySelector(".network-list");
if (networkList) {
    window.setTimeout(() => {
        window.location.reload();
    }, 10000);
}

const uploadForm = document.getElementById("image-upload-form");
const imageFile = document.getElementById("image-file");
const uploadButton = document.getElementById("upload-button");
const uploadStatus = document.getElementById("upload-status");
const imageDirection = document.getElementById("image-direction");
const imageMode = document.getElementById("image-mode");
const imageDither = document.getElementById("image-dither");
const imageSerpentine = document.getElementById("image-serpentine");
const imageBrightness = document.getElementById("image-brightness");
const imageContrast = document.getElementById("image-contrast");
const imageSaturation = document.getElementById("image-saturation");
const brightnessValue = document.getElementById("brightness-value");
const contrastValue = document.getElementById("contrast-value");
const saturationValue = document.getElementById("saturation-value");
const paletteStatus = document.getElementById("palette-status");
const conversionPreview = document.getElementById("conversion-preview");
const convertedImagePreview = document.getElementById("converted-image-preview");
const conversionPreviewStatus = document.getElementById("conversion-preview-status");
const maxImageBytes = 5 * 1024 * 1024;
const maxSourceBytes = 25 * 1024 * 1024;

const filePreview = document.getElementById("file-preview");
const previewImage = document.getElementById("preview-image");
const previewTitle = document.getElementById("preview-title");
const previewStatus = document.getElementById("preview-status");
const closePreview = document.getElementById("close-preview");

if (filePreview && previewImage && previewTitle && previewStatus && closePreview) {
    document.querySelectorAll(".preview-button").forEach((button) => {
        button.addEventListener("click", () => {
            const fileName = button.closest(".file-item").querySelector(".file-name").textContent;
            filePreview.hidden = false;
            previewTitle.textContent = fileName;
            previewStatus.textContent = "Loading preview...";
            previewImage.alt = fileName;
            previewImage.src = "/preview/" + button.dataset.previewGeneration +
                "-" + button.dataset.previewId + ".bmp";
            filePreview.scrollIntoView({ behavior: "smooth", block: "nearest" });
        });
    });

    previewImage.addEventListener("load", () => {
        previewStatus.textContent = "";
    });
    previewImage.addEventListener("error", () => {
        previewStatus.textContent = "This BMP could not be previewed.";
    });
    closePreview.addEventListener("click", () => {
        previewImage.removeAttribute("src");
        filePreview.hidden = true;
    });
}

document.querySelectorAll(".delete-form").forEach((form) => {
    form.addEventListener("submit", (event) => {
        const fileName = form.closest(".file-item").querySelector(".file-name").textContent;
        if (!window.confirm("Remove " + fileName + " from /pic?")) {
            event.preventDefault();
        }
    });
});

if (uploadForm && imageFile && uploadButton && uploadStatus &&
    imageDirection && imageMode && imageDither && imageSerpentine &&
    imageBrightness && imageContrast && imageSaturation && brightnessValue &&
    contrastValue && saturationValue && paletteStatus && conversionPreview &&
    convertedImagePreview && conversionPreviewStatus) {
    const converter = window.PhotoPainterImageConverter;
    let palette = null;
    let sourceImage = null;
    let currentConversion = null;
    let previewTimer = 0;
    let fileLoadGeneration = 0;
    let isUploading = false;

    function updateUploadButton() {
        uploadButton.disabled = isUploading || !palette || !sourceImage ||
            !currentConversion;
    }

    function getConversionOptions() {
        return {
            direction: imageDirection.value,
            mode: imageMode.value,
            dither: imageDither.value,
            serpentine: imageSerpentine.checked,
            brightness: Number(imageBrightness.value),
            contrast: Number(imageContrast.value),
            saturation: Number(imageSaturation.value)
        };
    }

    function updateAdjustmentValues() {
        brightnessValue.value = imageBrightness.value;
        contrastValue.value = imageContrast.value;
        saturationValue.value = imageSaturation.value + "%";
    }

    function renderConversionPreview() {
        currentConversion = null;
        updateUploadButton();
        if (!sourceImage || !palette) {
            return;
        }

        try {
            const converted = converter.convertImage(
                sourceImage,
                getConversionOptions(),
                palette
            );
            convertedImagePreview.width = converted.width;
            convertedImagePreview.height = converted.height;
            const context = convertedImagePreview.getContext("2d");
            if (!context) {
                throw new Error("This browser could not display the converted preview.");
            }
            context.putImageData(converted.imageData, 0, 0);
            currentConversion = converted;
            conversionPreview.hidden = false;
            conversionPreviewStatus.textContent =
                "BMP validation passed: " + converted.width + " × " +
                converted.height + ", " +
                converted.validation.bytes.toLocaleString("en-US") +
                " bytes; every pixel matches N-color.act.";
        } catch (error) {
            conversionPreview.hidden = false;
            conversionPreviewStatus.textContent = error instanceof Error
                ? error.message
                : "Image conversion or BMP validation failed.";
        }
        updateUploadButton();
    }

    function scheduleConversionPreview() {
        currentConversion = null;
        updateUploadButton();
        if (previewTimer) {
            window.clearTimeout(previewTimer);
        }
        conversionPreview.hidden = !sourceImage;
        if (sourceImage && palette) {
            conversionPreviewStatus.textContent = "Updating preview and validating BMP...";
            previewTimer = window.setTimeout(() => {
                previewTimer = 0;
                renderConversionPreview();
            }, 120);
        }
    }

    async function prepareSelectedFile() {
        const file = imageFile.files[0];
        const generation = ++fileLoadGeneration;
        sourceImage = null;
        currentConversion = null;
        conversionPreview.hidden = !file;
        updateUploadButton();

        if (!file) {
            conversionPreviewStatus.textContent = "";
            return;
        }
        if (file.size > maxSourceBytes) {
            conversionPreviewStatus.textContent = "Choose an image no larger than 25 MiB.";
            return;
        }
        if (!/\.(bmp|jpe?g|png|webp|gif|avif)$/i.test(file.name)) {
            conversionPreviewStatus.textContent =
                "Choose a BMP, JPEG, PNG, WebP, GIF, or AVIF image.";
            return;
        }

        conversionPreviewStatus.textContent = "Loading " + file.name + "...";
        try {
            const image = await converter.loadImage(file);
            if (generation !== fileLoadGeneration) {
                return;
            }
            sourceImage = image;
            scheduleConversionPreview();
        } catch (error) {
            if (generation !== fileLoadGeneration) {
                return;
            }
            conversionPreviewStatus.textContent = error instanceof Error
                ? error.message
                : "This browser could not load the selected image.";
        }
        updateUploadButton();
    }

    async function uploadFile(url, filename, body) {
        const response = await fetch(url, {
            method: "POST",
            headers: {
                "Content-Type": "application/octet-stream",
                "X-Filename": filename
            },
            body
        });
        const responseHtml = await response.text();
        const resultPage = new DOMParser().parseFromString(responseHtml, "text/html");
        const serverStatus = resultPage.getElementById("upload-result");
        if (serverStatus) {
            return serverStatus.textContent;
        }
        if (!response.ok) {
            throw new Error("Upload failed (HTTP " + response.status + ").");
        }
        throw new Error("The device returned an unreadable upload result.");
    }

    imageFile.addEventListener("change", prepareSelectedFile);
    [imageDirection, imageMode, imageDither, imageSerpentine].forEach((control) => {
        control.addEventListener("change", () => {
            imageSerpentine.disabled = imageDither.value !== "floyd-steinberg";
            scheduleConversionPreview();
        });
    });
    [imageBrightness, imageContrast, imageSaturation].forEach((control) => {
        control.addEventListener("input", () => {
            updateAdjustmentValues();
            scheduleConversionPreview();
        });
    });
    imageSerpentine.disabled = imageDither.value !== "floyd-steinberg";
    updateAdjustmentValues();
    updateUploadButton();

    converter.fetchActPalette("/tools/E-PAPER-ACT/N-color.act").then((loadedPalette) => {
        palette = loadedPalette;
        paletteStatus.textContent =
            "Loaded N-color.act from /tools/E-PAPER-ACT on the SD card.";
        if (sourceImage) {
            scheduleConversionPreview();
        }
        updateUploadButton();
    }).catch((error) => {
        paletteStatus.textContent = error instanceof Error
            ? error.message
            : "Could not load N-color.act from the SD card.";
        updateUploadButton();
    });

    uploadForm.addEventListener("submit", async (event) => {
        event.preventDefault();
        const file = imageFile.files[0];
        if (!file || !sourceImage || !palette || !currentConversion || isUploading) {
            uploadStatus.textContent =
                "Select a valid image and wait for palette loading, preview, and BMP validation.";
            return;
        }
        if (currentConversion.blob.size > maxImageBytes) {
            uploadStatus.textContent =
                "The converted BMP exceeds the device's 5 MiB upload limit.";
            return;
        }

        isUploading = true;
        updateUploadButton();
        let bmpSavedStatus = "";
        try {
            const converted = currentConversion;
            const extensionIndex = file.name.lastIndexOf(".");
            const extension = file.name.slice(extensionIndex);
            const fileStem = file.name.slice(0, extensionIndex);
            const safeFileStem = fileStem
                .replace(/[^A-Za-z0-9._-]/g, "_")
                .replace(/^[^A-Za-z0-9]+/, "");
            const outputName = (safeFileStem.slice(0, 44) || "image") + ".bmp";
            const originalName =
                (safeFileStem.slice(0, 48 - extension.length) || "image") +
                extension;
            uploadStatus.textContent =
                "Uploading validated " + outputName + " (" + converted.width +
                " × " + converted.height + ")...";
            const bmpResult = await uploadFile(
                "/upload.cgi",
                outputName,
                converted.blob
            );
            if (!bmpResult.startsWith("Saved to /pic:")) {
                uploadStatus.textContent = bmpResult;
                return;
            }
            bmpSavedStatus = bmpResult;

            uploadStatus.textContent =
                bmpSavedStatus + " Uploading original " + originalName +
                " to /pic_raw...";
            const rawResult = await uploadFile(
                "/upload_raw.cgi",
                originalName,
                file
            );
            if (!rawResult.startsWith("Saved to /pic_raw:")) {
                uploadStatus.textContent =
                    bmpSavedStatus + " Original was not saved: " + rawResult;
                return;
            }

            uploadStatus.textContent =
                bmpSavedStatus + " " + rawResult.replace(
                    "Saved to /pic_raw:",
                    "Original saved to /pic_raw:"
                );
            window.setTimeout(() => {
                window.location.assign("/images");
            }, 1000);
        } catch (error) {
            const errorMessage = error instanceof Error
                ? error.message
                : "Conversion or upload failed. Check the Wi-Fi connection and try again.";
            uploadStatus.textContent = bmpSavedStatus
                ? bmpSavedStatus + " Original upload failed: " + errorMessage
                : errorMessage;
        } finally {
            isUploading = false;
            updateUploadButton();
        }
    });
}
