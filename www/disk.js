function diskSetStatus(message, isError) {
    var status = document.getElementById("disk-status");
    status.textContent = message;
    status.className = "status-text" + (isError ? " status-error" : "");
}

var diskNameDialogContext = null;
var diskNameRequestPending = false;

function diskOpenNameDialog(mode, disk, actionButton) {
    var dialog = document.getElementById("disk-name-dialog");
    var nameInput = document.getElementById("disk-name-input");
    var extensionIndex = disk.name.lastIndexOf(".");
    var extension = extensionIndex >= 0 ? disk.name.substring(extensionIndex) : "";
    var stem = extensionIndex >= 0 ? disk.name.substring(0, extensionIndex) : disk.name;
    diskNameDialogContext = {
        mode: mode,
        disk: disk,
        actionButton: actionButton
    };
    document.getElementById("disk-name-heading").textContent =
        mode === "copy" ? "Copy disk image" : "Rename disk image";
    document.getElementById("disk-name-description").textContent =
        mode === "copy"
            ? "Choose a filename for the copy of " + disk.name + "."
            : "Rename " + disk.name + ".";
    document.getElementById("disk-name-submit").textContent =
        mode === "copy" ? "Copy disk" : "Rename disk";
    nameInput.value = mode === "copy" ? stem + "-copy" + extension : disk.name;
    dialog.showModal();
    nameInput.focus();
    nameInput.select();
}

function diskSubmitNameDialog(event) {
    event.preventDefault();
    if (!diskNameDialogContext || diskNameRequestPending) return;

    var context = diskNameDialogContext;
    var nameInput = document.getElementById("disk-name-input");
    var newName = nameInput.value.trim();
    if (!newName) {
        nameInput.setCustomValidity("Enter a filename.");
        nameInput.reportValidity();
        return;
    }
    nameInput.setCustomValidity("");
    context.actionButton.disabled = true;
    diskNameRequestPending = true;
    document.getElementById("disk-name-submit").disabled = true;
    document.getElementById("disk-name-cancel").disabled = true;
    diskSetStatus((context.mode === "copy" ? "Copying " : "Renaming ") +
        context.disk.name + "...", false);

    $.ajax({
        type: "POST",
        url: context.mode === "copy" ? "copy/disk" : "rename/disk",
        data: JSON.stringify({name: context.disk.name, new_name: newName}),
        contentType: "application/json",
        dataType: "json",
        success: function(response) {
            if (!response || response.result !== "success") {
                diskSetStatus(response && response.message
                    ? response.message
                    : "Could not " + context.mode + " the disk.", true);
                diskNameRequestPending = false;
                context.actionButton.disabled = false;
                document.getElementById("disk-name-submit").disabled = false;
                document.getElementById("disk-name-cancel").disabled = false;
                return;
            }
            document.getElementById("disk-name-dialog").close();
            diskNameDialogContext = null;
            diskNameRequestPending = false;
            diskSetStatus(context.mode === "copy"
                ? "Disk copied successfully as " + response.name + "."
                : "Disk renamed successfully to " + response.name + ".", false);
            diskLoad();
        },
        error: function() {
            diskSetStatus("Could not contact the server.", true);
            diskNameRequestPending = false;
            context.actionButton.disabled = false;
            document.getElementById("disk-name-submit").disabled = false;
            document.getElementById("disk-name-cancel").disabled = false;
        }
    });
}

function diskLoad() {
    diskSetStatus("Loading disks...", false);
    $.ajax({
        type: "POST",
        url: "get/disks",
        data: "{}",
        contentType: "application/json",
        dataType: "json",
        success: function(response) {
            if (!response || response.result !== "success") {
                diskSetStatus("Could not read the configured disk folder.", true);
                return;
            }
            var disks = Array.isArray(response.disk_images) ? response.disk_images : [];
            $.ajax({
                type: "POST",
                url: "get/qemu",
                data: "{}",
                contentType: "application/json",
                dataType: "json",
                success: function(machineResponse) {
                    if (!machineResponse ||
                        machineResponse.result === "error" ||
                        !Array.isArray(machineResponse.machines) ||
                        machineResponse.machines.some(function(machine) {
                            return !machine || !machine.config ||
                                typeof machine.config !== "object" ||
                                (machine.config.diskImages !== undefined &&
                                    !Array.isArray(machine.config.diskImages));
                        })) {
                        diskRender(disks, [], false);
                        diskSetStatus("Could not determine VM disk usage; deletion is unavailable.", true);
                        return;
                    }
                    diskRender(disks, machineResponse.machines, true);
                    diskSetStatus("", false);
                },
                error: function() {
                    diskRender(disks, [], false);
                    diskSetStatus("Could not determine VM disk usage; deletion is unavailable.", true);
                }
            });
        },
        error: function() {
            diskSetStatus("Could not contact the server.", true);
        }
    });
}

function diskFormatSize(sizeBytes) {
    var size = Number(sizeBytes);
    if (!Number.isFinite(size) || size < 0) return "Unknown";
    var units = ["B", "KiB", "MiB", "GiB", "TiB"];
    var unit = 0;
    while (size >= 1024 && unit < units.length - 1) {
        size /= 1024;
        unit++;
    }
    return size.toFixed(unit === 0 ? 0 : 2) + " " + units[unit];
}

function diskRender(disks, machines, usageKnown) {
    var container = document.getElementById("disk-list");
    container.replaceChildren();
    if (disks.length === 0) {
        var empty = document.createElement("p");
        empty.className = "empty-state";
        empty.textContent = "No disk images found.";
        container.appendChild(empty);
        return;
    }

    var usersByPath = Object.create(null);
    if (usageKnown) {
        machines.forEach(function(machine) {
            var machineName = machine.name || machine.config.name || "Unnamed VM";
            var configuredDisks = Array.isArray(machine.config.diskImages)
                ? machine.config.diskImages : [];
            configuredDisks.forEach(function(configuredDisk) {
                if (!configuredDisk || typeof configuredDisk.path !== "string") return;
                var users = usersByPath[configuredDisk.path] || [];
                if (users.indexOf(machineName) < 0) users.push(machineName);
                usersByPath[configuredDisk.path] = users;
            });
        });
    }

    var table = document.createElement("table");
    var header = table.createTHead().insertRow();
    ["Name", "Format", "File size", "Location", "Used by",
        "Resize to (GiB)", "Actions"].forEach(
        function(label) {
            var cell = document.createElement("th");
            cell.scope = "col";
            cell.textContent = label;
            header.appendChild(cell);
        });
    var body = table.createTBody();
    disks.forEach(function(disk) {
        var row = body.insertRow();
        row.insertCell().textContent = disk.name || "";
        row.insertCell().textContent = disk.format || "";
        row.insertCell().textContent = diskFormatSize(disk.size_bytes);
        row.insertCell().textContent = disk.path || "";
        var users = usersByPath[disk.path] || [];
        row.insertCell().textContent = !usageKnown
            ? "Unavailable" : (users.length ? users.join(", ") : "Not in use");

        var sizeCell = row.insertCell();
        var sizeInput = document.createElement("input");
        sizeInput.type = "number";
        sizeInput.min = "1";
        sizeInput.max = "1024";
        sizeInput.step = "1";
        sizeInput.required = true;
        sizeInput.setAttribute("aria-label", "New size in GiB for " + (disk.name || "disk"));
        sizeCell.appendChild(sizeInput);

        var actionCell = row.insertCell();
        var actions = document.createElement("div");
        actions.className = "disk-actions";
        if (usageKnown) {
            var copyButton = document.createElement("button");
            copyButton.type = "button";
            copyButton.textContent = "Copy";
            copyButton.setAttribute("aria-label",
                "Copy disk image " + (disk.name || ""));
            copyButton.addEventListener("click", function() {
                diskOpenNameDialog("copy", disk, copyButton);
            });
            actions.appendChild(copyButton);

            if (users.length === 0) {
                var renameButton = document.createElement("button");
                renameButton.type = "button";
                renameButton.textContent = "Rename";
                renameButton.setAttribute("aria-label",
                    "Rename disk image " + (disk.name || ""));
                renameButton.addEventListener("click", function() {
                    diskOpenNameDialog("rename", disk, renameButton);
                });
                actions.appendChild(renameButton);

                var deleteButton = document.createElement("button");
                deleteButton.type = "button";
                deleteButton.textContent = "Delete";
                deleteButton.setAttribute("aria-label",
                    "Delete disk image " + (disk.name || ""));
                deleteButton.addEventListener("click", function() {
                    if (!window.confirm("Permanently delete disk image \"" +
                        (disk.name || "") + "\"?")) return;
                    deleteButton.disabled = true;
                    diskSetStatus("Deleting " + disk.name + "...", false);
                    $.ajax({
                        type: "POST",
                        url: "delete/disk",
                        data: JSON.stringify({name: disk.name}),
                        contentType: "application/json",
                        dataType: "json",
                        success: function(response) {
                            if (!response || response.result !== "success") {
                                diskSetStatus(response && response.message
                                    ? response.message : "Could not delete the disk.", true);
                                deleteButton.disabled = false;
                                return;
                            }
                            diskSetStatus("Disk deleted successfully.", false);
                            diskLoad();
                        },
                        error: function() {
                            diskSetStatus("Could not contact the server.", true);
                            deleteButton.disabled = false;
                        }
                    });
                });
                actions.appendChild(deleteButton);
            }
        } else {
            var unavailable = document.createElement("span");
            unavailable.textContent = "Usage unavailable";
            actions.appendChild(unavailable);
        }

        var resizeButton = document.createElement("button");
        resizeButton.type = "button";
        resizeButton.textContent = "Resize";
        resizeButton.addEventListener("click", function() {
            if (!sizeInput.reportValidity()) return;
            var size = Number(sizeInput.value);
            if (!Number.isInteger(size) || size < 1 || size > 1024) return;
            if (!window.confirm("Increase " + disk.name + " to " + size + " GiB?")) return;
            resizeButton.disabled = true;
            diskSetStatus("Resizing " + disk.name + "...", false);
            $.ajax({
                type: "POST",
                url: "resize/disk",
                data: JSON.stringify({name: disk.name, size_gib: size}),
                contentType: "application/json",
                dataType: "json",
                success: function(response) {
                    if (!response || response.result !== "success") {
                        diskSetStatus(response && response.message
                            ? response.message : "Could not resize the disk.", true);
                        resizeButton.disabled = false;
                        return;
                    }
                    diskSetStatus("Disk resized successfully.", false);
                    diskLoad();
                },
                error: function() {
                    diskSetStatus("Could not contact the server.", true);
                    resizeButton.disabled = false;
                }
            });
        });
        actions.appendChild(resizeButton);
        actionCell.appendChild(actions);
    });
    container.appendChild(table);
}

document.addEventListener("DOMContentLoaded", function() {
    loadMenu();
    document.getElementById("disk-name-form").addEventListener(
        "submit", diskSubmitNameDialog);
    document.getElementById("disk-name-cancel").addEventListener("click", function() {
        document.getElementById("disk-name-dialog").close();
        diskNameDialogContext = null;
    });
    document.getElementById("disk-name-dialog").addEventListener("cancel", function(event) {
        if (diskNameRequestPending) {
            event.preventDefault();
        } else {
            diskNameDialogContext = null;
        }
    });
    document.getElementById("disk-reload").addEventListener("click", function() {
        diskLoad();
    });
    diskLoad();
});
