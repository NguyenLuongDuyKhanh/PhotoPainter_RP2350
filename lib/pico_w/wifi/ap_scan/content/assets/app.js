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
const maxImageBytes = 5 * 1024 * 1024;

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

if (uploadForm && imageFile && uploadButton && uploadStatus) {
    uploadForm.addEventListener("submit", async (event) => {
        event.preventDefault();
        const file = imageFile.files[0];
        if (!file) return;
        if (file.size > maxImageBytes) {
            uploadStatus.textContent = "Choose an image no larger than 5 MiB.";
            return;
        }
        if (!/\.bmp$/i.test(file.name)) {
            uploadStatus.textContent = "Choose a BMP image.";
            return;
        }
        if (!/^[A-Za-z0-9][A-Za-z0-9._-]{0,47}$/.test(file.name)) {
            uploadStatus.textContent =
                "Use a filename with up to 48 letters, numbers, '.', '_' or '-'.";
            return;
        }

        uploadButton.disabled = true;
        uploadStatus.textContent = "Uploading " + file.name + "...";
        try {
            const response = await fetch("/upload.cgi", {
                method: "POST",
                headers: {
                    "Content-Type": "application/octet-stream",
                    "X-Filename": file.name
                },
                body: file
            });
            const responseHtml = await response.text();
            const resultPage = new DOMParser().parseFromString(responseHtml, "text/html");
            const serverStatus = resultPage.getElementById("upload-result");
            if (serverStatus) {
                uploadStatus.textContent = serverStatus.textContent;
                if (serverStatus.textContent.startsWith("Saved to /pic:")) {
                    window.setTimeout(() => {
                        window.location.assign("/images");
                    }, 1000);
                }
            } else if (!response.ok) {
                uploadStatus.textContent = "Upload failed (HTTP " + response.status + ").";
            } else {
                uploadStatus.textContent = "Upload finished.";
            }
        } catch (error) {
            uploadStatus.textContent = "Upload failed. Check the Wi-Fi connection and try again.";
        } finally {
            uploadButton.disabled = false;
        }
    });
}
