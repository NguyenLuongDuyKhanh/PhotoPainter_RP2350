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

if (uploadForm && imageFile && uploadButton && uploadStatus) {
    uploadForm.addEventListener("submit", async (event) => {
        event.preventDefault();
        const file = imageFile.files[0];
        if (!file) return;
        if (file.size > maxImageBytes) {
            uploadStatus.textContent = "Choose an image no larger than 5 MiB.";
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
