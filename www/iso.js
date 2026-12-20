function isoSetStatus(message, isError) {
    var status = document.getElementById("iso-status");
    status.textContent = message;
    status.className = "status-text" + (isError ? " status-error" : "");
}

function isoFormatSize(sizeBytes) {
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

function isoLoad() {
    isoSetStatus("Loading ISO files...", false);
    $.ajax({
        type: "POST",
        url: "get/isos",
        data: "{}",
        contentType: "application/json",
        dataType: "json",
        success: function(response) {
            if (!response || response.result !== "success") {
                isoSetStatus("Could not read the configured ISO folder.", true);
                return;
            }
            isoRender(Array.isArray(response.isos) ? response.isos : []);
            isoSetStatus("", false);
        },
        error: function() {
            isoSetStatus("Could not contact the server.", true);
        }
    });
}

function isoRender(isos) {
    var container = document.getElementById("iso-list");
    container.replaceChildren();
    if (isos.length === 0) {
        var empty = document.createElement("p");
        empty.className = "empty-state";
        empty.textContent = "No ISO files found.";
        container.appendChild(empty);
        return;
    }

    var table = document.createElement("table");
    var header = table.createTHead().insertRow();
    ["Name", "File size", "Location"].forEach(function(label) {
        var cell = document.createElement("th");
        cell.scope = "col";
        cell.textContent = label;
        header.appendChild(cell);
    });
    var body = table.createTBody();
    isos.forEach(function(iso) {
        var row = body.insertRow();
        row.insertCell().textContent = iso.name || "";
        row.insertCell().textContent = isoFormatSize(iso.size_bytes);
        row.insertCell().textContent = iso.path || "";
    });
    container.appendChild(table);
}

document.addEventListener("DOMContentLoaded", function() {
    loadMenu();
    document.getElementById("iso-reload").addEventListener("click", function() {
        isoLoad();
    });
    isoLoad();
});
