var qemuMachines = [];
var qemuSwitches = [];
var qemuDiskImages = [];
var qemuIsoImages = [];
var qemuSelectedName = "";
var qemuImagesToDelete = [];
var qemuSaveInProgress = false;
var qemuCloneInProgress = false;
var qemuMachineLoadId = 0;
var qemuCreateNewDiskValue = "__create_new_disk__";

function qemuSetStatus(message, isError) {
    var status = document.getElementById("qemu-status");
    if (!status) return;
    status.textContent = message;
    status.className = "status-text" + (isError ? " status-error" : "");
}

function qemuRequest(url, data, onSuccess, onFailure) {
    $.ajax({
        type: "POST",
        url: url,
        data: JSON.stringify(data || {}),
        contentType: "application/json",
        dataType: "json",
        success: function(response) {
            if (!response || response.result === "error") {
                qemuSetStatus(response && response.message
                    ? response.message : "The QEMU operation failed.", true);
                if (onFailure) onFailure();
                return;
            }
            if (onSuccess) onSuccess(response);
        },
        error: function() {
            qemuSetStatus("Could not contact the server.", true);
            if (onFailure) onFailure();
        }
    });
}

function qemuFind(name) {
    return qemuMachines.find(function(machine) { return machine.name === name; }) || null;
}

function qemuArchitecture(config) {
    if (config.architecture) return config.architecture;
    var match = /(?:^|\/)qemu-system-([A-Za-z0-9_-]+)$/.exec(config.cmd || "");
    return match ? match[1] : "x86_64";
}

function qemuLoad(preserveStatus, loadImages) {
    qemuRequest("get/qemu", {}, function(response) {
        qemuMachines = Array.isArray(response.machines) ? response.machines : [];
        qemuRenderList();
        if (qemuSelectedName) {
            var selected = qemuFind(qemuSelectedName);
            if (selected) qemuShowDetails(selected);
            else qemuHideDetails();
        }
        function finishLoad(vdeError) {
            if (!loadImages) {
                if (!preserveStatus) {
                    qemuSetStatus(vdeError || "", !!vdeError);
                }
                return;
            }
            qemuRequest("get/qemu/images", {}, function(imageResponse) {
                qemuDiskImages = Array.isArray(imageResponse.disk_images)
                    ? imageResponse.disk_images : [];
                qemuIsoImages = Array.isArray(imageResponse.isos)
                    ? imageResponse.isos : [];
                if (!preserveStatus) qemuSetStatus(vdeError || "", !!vdeError);
            }, function() {
                qemuDiskImages = [];
                qemuIsoImages = [];
                if (!preserveStatus) {
                    qemuSetStatus(vdeError || "Could not load disk and ISO images.", true);
                }
            });
        }
        qemuRequest("get/vdeswitch", {}, function(switchResponse) {
            qemuSwitches = Array.isArray(switchResponse.switches)
                ? switchResponse.switches : [];
            finishLoad("");
        }, function() {
            qemuSwitches = [];
            finishLoad("Could not load VDE switches.");
        });
    });
}

function qemuRenderList() {
    var list = document.getElementById("qemu-list");
    list.replaceChildren();
    if (qemuMachines.length === 0) {
        var empty = document.createElement("p");
        empty.className = "empty-state";
        empty.textContent = "No virtual machines configured.";
        list.appendChild(empty);
        return;
    }

    qemuMachines.forEach(function(machine) {
        var button = document.createElement("button");
        button.type = "button";
        button.className = "switch-list-item";
        button.setAttribute("aria-pressed",
            machine.name === qemuSelectedName ? "true" : "false");

        var name = document.createElement("span");
        name.className = "switch-list-name";
        name.textContent = machine.name;
        var status = document.createElement("span");
        status.className = "process-status" + (machine.running ? " is-running" : "");
        status.textContent = machine.running ? "Running" : "Stopped";
        button.appendChild(name);
        button.appendChild(status);
        button.addEventListener("click", function() {
            qemuSelectedName = machine.name;
            qemuRenderList();
            qemuShowDetails(machine);
        });
        list.appendChild(button);
    });
}

function qemuNetworkSummary(machineConfig) {
    var interfaces = machineConfig.networkInterfaces || [];
    if (interfaces.length === 0) return "None";
    return interfaces.map(function(network) {
        if (network.type === "vdeswitch") {
            return "VDE: " + (network.switch_name || network.ifname || "unconfigured");
        }
        if (network.type === "user") return "User-mode NAT";
        if (network.type === "custom" &&
            (network.additional_args || "").match(/(?:^|\s)-(?:net none|nic none)(?:\s|$)/)) return "None";
        return network.type || "Network";
    }).join(", ");
}

function qemuShowDetails(machine) {
    var config = machine.config || {};
    document.getElementById("qemu-detail").hidden = false;
    document.getElementById("qemu-detail-heading").textContent =
        "Virtual machine: " + machine.name;
    var status = document.getElementById("qemu-machine-status");
    status.textContent = machine.running ? "Running" : "Stopped";
    status.className = "process-status" + (machine.running ? " is-running" : "");
    document.getElementById("qemu-exit-code").textContent =
        machine.exitCode >= 0 ? machine.exitCode : "Not available";
    document.getElementById("qemu-system-summary").textContent =
        (config.architecture || "x86_64") +
        (config.kvm_enabled ? " (KVM enabled)" : " (KVM disabled)");
    document.getElementById("qemu-resource-summary").textContent =
        (config.cores || "Not set") + " core(s), " +
        (config.memory || "Not set") + " MB";
    var restartCount = Number(machine.restartCount) || 0;
    document.getElementById("qemu-restart-summary").textContent =
        config.restart_on_failure
            ? (!machine.running && restartCount >= 5
                ? "Limit reached; manual start required (5/5)"
                : restartCount + "/5 attempts")
            : "Disabled";
    document.getElementById("qemu-network-summary").textContent =
        qemuNetworkSummary(config);
    document.getElementById("qemu-disk-summary").textContent =
        (config.diskImages || []).map(function(disk) {
            return (disk.device === "cdrom" ? "CD-ROM: " : "Disk: ") +
                (disk.name || disk.path || "No image");
        }).join(", ") || "None";
    document.getElementById("qemu-display-summary").textContent =
        config.display === "none" ? "None" :
            (config.display === "vnc"
                ? (Number(config.vnc_remote)
                    ? "VNC on all interfaces:" + (config.vnc_port || 5900) +
                        (config.vnc_password_id ? " (password protected)" : " (open)")
                    : "VNC on localhost:" + (config.vnc_port || 5900))
                : "Configured");
    document.getElementById("qemu-start").disabled = !!machine.running;
    document.getElementById("qemu-stop").disabled = !machine.running;
    document.getElementById("qemu-vnc").disabled =
        !machine.running || config.display !== "vnc";

    var commandLine = document.getElementById("qemu-command-line");
    commandLine.replaceChildren();
    qemuAddOutput(commandLine, "QEMU command line", machine.commandLine);

    var output = document.getElementById("qemu-output");
    output.replaceChildren();
    qemuAddOutput(output, "QEMU stdout", machine.stdout);
    qemuAddOutput(output, "QEMU stderr", machine.stderr);
}

function qemuAddOutput(container, title, value) {
    var panel = document.createElement("section");
    panel.className = "output-panel";
    var heading = document.createElement("h4");
    heading.textContent = title;
    var output = document.createElement("pre");
    output.textContent = value || "";
    output.setAttribute("aria-label", title);
    panel.appendChild(heading);
    panel.appendChild(output);
    container.appendChild(panel);
}

function qemuHideDetails() {
    qemuSelectedName = "";
    document.getElementById("qemu-detail").hidden = true;
    qemuRenderList();
}

function qemuCollectUsedMacAddresses(exceptName) {
    var used = Object.create(null);
    qemuMachines.forEach(function(machine) {
        if (machine.name === exceptName || !machine.config) return;
        (machine.config.networkInterfaces || []).forEach(function(network) {
            if (typeof network.macAddress === "string" && network.macAddress) {
                used[network.macAddress.toLowerCase()] = true;
            }
        });
    });
    return used;
}

function qemuNextMacAddress(used) {
    for (var suffix = 1; suffix <= 0xffffff; ++suffix) {
        var mac = "52:54:00:" +
            ("0" + ((suffix >> 16) & 0xff).toString(16)).slice(-2) + ":" +
            ("0" + ((suffix >> 8) & 0xff).toString(16)).slice(-2) + ":" +
            ("0" + (suffix & 0xff).toString(16)).slice(-2);
        if (!used[mac]) {
            used[mac] = true;
            return mac;
        }
    }
    return "";
}

function qemuAssignMissingMacAddresses() {
    var originalName = document.getElementById("qemu-original-name").value;
    var used = qemuCollectUsedMacAddresses(originalName);
    var rows = document.querySelectorAll(
        "#qemu-network-editor .qemu-network-row");
    Array.prototype.forEach.call(rows, function(row) {
        var mac = row.querySelector(".qemu-network-mac").value.trim().toLowerCase();
        if (mac) used[mac] = true;
    });
    Array.prototype.forEach.call(rows, function(row) {
        if (row.querySelector(".qemu-network-type").value === "none") return;
        var input = row.querySelector(".qemu-network-mac");
        if (!input.value.trim()) input.value = qemuNextMacAddress(used);
    });
}

function qemuAddNetworkRow(network) {
    network = network || {};
    var row = document.createElement("div");
    row.className = "plug-editor-row qemu-network-row";

    var typeLabel = document.createElement("label");
    typeLabel.textContent = "Interface type";
    var typeSelect = document.createElement("select");
    typeSelect.className = "qemu-network-type";
    [
        ["user", "User-mode NAT"],
        ["vdeswitch", "VDE switch"],
        ["tap", "Host TAP"],
        ["none", "No network"]
    ].forEach(function(data) {
        var option = document.createElement("option");
        option.value = data[0];
        option.textContent = data[1];
        typeSelect.appendChild(option);
    });
    var originalType = network.type === "custom" &&
        (network.additional_args || "").match(/(?:^|\s)-(?:net none|nic none)(?:\s|$)/)
        ? "none" : (network.type || "user");
    typeSelect.value = originalType;
    typeLabel.appendChild(typeSelect);
    row.appendChild(typeLabel);

    var modelLabel = document.createElement("label");
    modelLabel.textContent = "Network adapter model";
    var modelSelect = document.createElement("select");
    modelSelect.className = "qemu-network-model";
    [
        ["virtio", "Virtio"],
        ["ne2k_isa", "NE2000 ISA"],
        ["e1000", "Intel E1000"]
    ].forEach(function(data) {
        var option = document.createElement("option");
        option.value = data[0];
        option.textContent = data[1];
        modelSelect.appendChild(option);
    });
    var model = network.model || "virtio";
    if (!Array.prototype.some.call(modelSelect.options, function(option) {
        return option.value === model;
    })) {
        var customModel = document.createElement("option");
        customModel.value = model;
        customModel.textContent = model;
        modelSelect.appendChild(customModel);
    }
    modelSelect.value = model;
    modelLabel.appendChild(modelSelect);
    row.appendChild(modelLabel);

    var switchLabel = document.createElement("label");
    switchLabel.textContent = "VDE switch";
    var switchSelect = document.createElement("select");
    switchSelect.className = "qemu-network-switch";
    var switchName = network.switch_name || "";
    if (!switchName && network.type === "vdeswitch" && network.ifname) {
        switchName = network.ifname.split("/").pop();
    }
    qemuSwitches.forEach(function(networkSwitch) {
        if (!/^[A-Za-z0-9_-]+$/.test(networkSwitch.name)) return;
        var option = document.createElement("option");
        option.value = networkSwitch.name;
        option.textContent = networkSwitch.name +
            (networkSwitch.running ? " (running)" : " (stopped)");
        switchSelect.appendChild(option);
    });
    if (switchName && !Array.prototype.some.call(switchSelect.options, function(option) {
        return option.value === switchName;
    })) {
        var missing = document.createElement("option");
        missing.value = switchName;
        missing.textContent = switchName + " (not configured)";
        switchSelect.appendChild(missing);
    }
    if (switchSelect.options.length === 0) {
        var noSwitches = document.createElement("option");
        noSwitches.value = "";
        noSwitches.textContent = "No configured VDE switches";
        switchSelect.appendChild(noSwitches);
    }
    switchSelect.value = switchName;
    switchLabel.appendChild(switchSelect);
    row.appendChild(switchLabel);

    var tapLabel = document.createElement("label");
    tapLabel.textContent = "TAP interface name";
    var tapInput = document.createElement("input");
    tapInput.className = "qemu-network-tap";
    tapInput.value = network.ifname || "";
    tapLabel.appendChild(tapInput);
    row.appendChild(tapLabel);

    var macLabel = document.createElement("label");
    macLabel.textContent = "MAC address";
    var macInput = document.createElement("input");
    macInput.className = "qemu-network-mac";
    macInput.type = "text";
    macInput.autocomplete = "off";
    macInput.placeholder = "52:54:00:00:00:01";
    macInput.pattern = "([0-9A-Fa-f]{2}:){5}[0-9A-Fa-f]{2}";
    macInput.value = network.macAddress || "";
    macLabel.appendChild(macInput);
    row.appendChild(macLabel);

    var remove = document.createElement("button");
    remove.type = "button";
    remove.textContent = "Remove";
    remove.addEventListener("click", function() { row.remove(); });
    row.appendChild(remove);

    function updateTypeFields() {
        modelLabel.hidden = typeSelect.value === "none";
        switchLabel.hidden = typeSelect.value !== "vdeswitch";
        tapLabel.hidden = typeSelect.value !== "tap";
        macLabel.hidden = typeSelect.value === "none";
    }
    typeSelect.addEventListener("change", function() {
        updateTypeFields();
        qemuAssignMissingMacAddresses();
    });
    updateTypeFields();
    document.getElementById("qemu-network-editor").appendChild(row);
}

function qemuGetDiskImages(type) {
    return type === "cdrom" ? qemuIsoImages : qemuDiskImages;
}

function qemuDiskFormatFromName(name) {
    var extension = (typeof name === "string"
        ? name.match(/\.[^.\/\\]+$/) : null) || [""];
    extension = extension[0].toLowerCase();
    var formats = {
        ".qcow2": "qcow2",
        ".qcow": "qcow",
        ".vmdk": "vmdk",
        ".vdi": "vdi",
        ".vhdx": "vhdx",
        ".img": "raw",
        ".raw": "raw",
        ".iso": "raw"
    };
    return formats[extension] || "";
}

function qemuDiskConnectionFromConfig(disk, diskType) {
    var validConnections = ["ide", "sata", "scsi", "usb", "virtio", "custom"];
    if (validConnections.indexOf(disk.connection) !== -1 &&
        (disk.connection !== "virtio" || diskType === "disk")) {
        return disk.connection;
    }

    var deviceModel = (disk.device_model || "").toLowerCase();
    var controller = (disk.controller_device || "").toLowerCase();
    var driveInterface = (disk.drive_interface || "").toLowerCase();
    if (deviceModel.indexOf("usb-") === 0 || controller.indexOf("xhci") !== -1) {
        return "usb";
    }
    if (controller.indexOf("ahci") !== -1) return "sata";
    if (deviceModel.indexOf("scsi-") === 0 ||
        controller.indexOf("scsi") !== -1 || driveInterface === "scsi" ||
        disk.device === "scsi") {
        return "scsi";
    }
    if (driveInterface === "ide") return "ide";
    if (driveInterface === "virtio") {
        return diskType === "disk" ? "virtio" : "custom";
    }
    if (driveInterface && driveInterface !== "none") return "custom";
    if (deviceModel.indexOf("virtio-") === 0) {
        return diskType === "disk" ? "virtio" : "custom";
    }
    if (driveInterface === "none") return "custom";
    if (disk.device === "virtio") {
        return diskType === "disk" ? "virtio" : "custom";
    }
    if (disk.device === "cdrom" || disk.device === "ide" ||
        /^hd[a-z][0-9]*$/i.test(disk.device || "")) {
        return "ide";
    }
    if (driveInterface || disk.device_model || disk.device_options ||
        disk.controller_device) return "custom";
    return diskType === "cdrom" ? "ide" : "virtio";
}

function qemuDiskConnectionSettings(connection, diskType, index) {
    var settings = {
        connection: connection,
        device: diskType === "cdrom" ? "cdrom" : "virtio"
    };
    if (connection === "ide") {
        if (diskType === "disk") settings.device = "ide";
    } else if (connection === "sata" || connection === "scsi" ||
        connection === "usb") {
        var driveId = "drive" + index;
        settings.drive_interface = "none";
        settings.drive_id = driveId;
        settings.drive_options = "media=" +
            (diskType === "cdrom" ? "cdrom" : "disk");
        if (connection === "sata") {
            var sataId = "sata" + index;
            settings.controller_device = "ahci,id=" + sataId;
            settings.device_model = diskType === "cdrom" ? "ide-cd" : "ide-hd";
            settings.device_options =
                "drive=" + driveId + ",bus=" + sataId + ".0";
        } else if (connection === "scsi") {
            var scsiId = "scsi" + index;
            settings.controller_device = "virtio-scsi-pci,id=" + scsiId;
            settings.device_model = diskType === "cdrom" ? "scsi-cd" : "scsi-hd";
            settings.device_options =
                "drive=" + driveId + ",bus=" + scsiId + ".0";
        } else {
            var usbId = "usb" + index;
            settings.controller_device = "qemu-xhci,id=" + usbId;
            settings.device_model = "usb-storage";
            settings.device_options =
                "drive=" + driveId + ",bus=" + usbId + ".0";
        }
    }
    return settings;
}

function qemuPopulateDiskImages(row, type, selectedPath, selectedFormat) {
    var select = row.querySelector(".qemu-disk-image");
    select.replaceChildren();
    var empty = document.createElement("option");
    empty.value = "";
    empty.textContent = type === "cdrom" ? "Select an ISO image" : "Select a disk image";
    select.appendChild(empty);

    var images = qemuGetDiskImages(type);
    images.forEach(function(image) {
        var option = document.createElement("option");
        option.value = image.path;
        option.textContent = image.name;
        option.dataset.format =
            qemuDiskFormatFromName(image.name) || image.format || "";
        option.dataset.name = image.name;
        option.dataset.canDelete = type === "disk" && image.can_delete ? "1" : "0";
        select.appendChild(option);
    });
    if (type === "disk") {
        var createNew = document.createElement("option");
        createNew.value = qemuCreateNewDiskValue;
        createNew.textContent = "Create new disk image...";
        select.appendChild(createNew);
    }
    if (selectedPath && !Array.prototype.some.call(select.options, function(option) {
        return option.value === selectedPath;
    })) {
        var missing = document.createElement("option");
        missing.value = selectedPath;
        missing.textContent = selectedPath;
        missing.dataset.format =
            selectedFormat || qemuDiskFormatFromName(selectedPath) || "";
        missing.dataset.canDelete = "0";
        select.appendChild(missing);
    }
    select.value = selectedPath || "";
    var selectedOption = select.options[select.selectedIndex];
    var formatSelect = row.querySelector(".qemu-disk-format");
    var format = selectedFormat || (selectedOption && selectedOption.dataset.format);
    if (format && formatSelect) {
        if (!Array.prototype.some.call(formatSelect.options, function(option) {
            return option.value === format;
        })) {
            var customFormat = document.createElement("option");
            customFormat.value = format;
            customFormat.textContent = format;
            formatSelect.appendChild(customFormat);
        }
        formatSelect.value = format;
    }
}

function qemuAddDiskRow(disk) {
    disk = disk || {};
    var row = document.createElement("div");
    row.className = "plug-editor-row qemu-disk-row";
    row.dataset.managed = disk.managed ? "1" : "0";
    row.dataset.managedOwner = disk.managed_owner || "";
    var diskType = disk.device === "cdrom" ? "cdrom" : "disk";

    var typeLabel = document.createElement("label");
    typeLabel.textContent = "Drive type";
    var typeSelect = document.createElement("select");
    typeSelect.className = "qemu-disk-type";
    [
        ["disk", "Virtual disk"],
        ["cdrom", "CD-ROM"]
    ].forEach(function(data) {
        var option = document.createElement("option");
        option.value = data[0];
        option.textContent = data[1];
        typeSelect.appendChild(option);
    });
    typeSelect.value = diskType;
    typeLabel.appendChild(typeSelect);
    row.appendChild(typeLabel);

    var connectionLabel = document.createElement("label");
    connectionLabel.textContent = "Connection / driver";
    var connectionSelect = document.createElement("select");
    connectionSelect.className = "qemu-disk-connection";
    connectionLabel.appendChild(connectionSelect);
    row.appendChild(connectionLabel);

    var imageLabel = document.createElement("label");
    imageLabel.textContent = "Image";
    var imageSelect = document.createElement("select");
    imageSelect.className = "qemu-disk-image";
    imageLabel.appendChild(imageSelect);
    row.appendChild(imageLabel);

    var sizeLabel = document.createElement("label");
    sizeLabel.textContent = "New disk size";
    var sizePreset = document.createElement("select");
    sizePreset.className = "qemu-disk-size-preset";
    sizePreset.setAttribute("aria-label", "Disk size preset");
    [
        ["", "Select a preset"],
        ["512M", "512 MB"],
        ["1G", "1 GB"],
        ["4G", "4 GB"],
        ["16G", "16 GB"],
        ["32G", "32 GB"]
    ].forEach(function(data) {
        var option = document.createElement("option");
        option.value = data[0];
        option.textContent = data[1];
        sizePreset.appendChild(option);
    });
    var sizeInput = document.createElement("input");
    sizeInput.className = "qemu-disk-size";
    sizeInput.type = "text";
    sizeInput.placeholder = "e.g. 512M or 20G";
    sizeInput.value = disk.size || (disk.size_gib ? disk.size_gib + "G" : "20G");
    sizePreset.value = sizeInput.value;
    sizePreset.addEventListener("change", function() {
        if (sizePreset.value) sizeInput.value = sizePreset.value;
    });
    sizeInput.addEventListener("input", function() {
        sizePreset.value = "";
    });
    sizeLabel.appendChild(sizePreset);
    sizeLabel.appendChild(sizeInput);
    row.appendChild(sizeLabel);

    var formatLabel = document.createElement("label");
    formatLabel.textContent = "Image format";
    var formatSelect = document.createElement("select");
    formatSelect.className = "qemu-disk-format";
    [
        ["qcow2", "qcow2"],
        ["raw", "raw"],
        ["qcow", "qcow"],
        ["vmdk", "VMDK"],
        ["vdi", "VDI"],
        ["vhdx", "VHDX"]
    ].forEach(function(data) {
        var option = document.createElement("option");
        option.value = data[0];
        option.textContent = data[1];
        formatSelect.appendChild(option);
    });
    formatSelect.value = "qcow2";
    formatLabel.appendChild(formatSelect);
    row.appendChild(formatLabel);

    var advanced = document.createElement("details");
    advanced.className = "qemu-disk-advanced";
    var advancedSummary = document.createElement("summary");
    advancedSummary.textContent = "Advanced QEMU drive settings";
    advanced.appendChild(advancedSummary);
    var advancedOptions = document.createElement("div");
    advancedOptions.className = "plug-editor-options";

    function addAdvancedField(labelText, className, value, placeholder, helpText) {
        var label = document.createElement("label");
        label.textContent = labelText;
        var input = document.createElement("input");
        input.className = className;
        input.type = "text";
        input.value = value || "";
        input.placeholder = placeholder;
        label.appendChild(input);
        if (helpText) {
            var help = document.createElement("small");
            help.textContent = helpText;
            label.appendChild(help);
        }
        advancedOptions.appendChild(label);
    }

    addAdvancedField(
        "Drive interface", "qemu-disk-interface", disk.drive_interface,
        "Leave blank for the current default",
        "For example, use none with a separately configured device.");
    addAdvancedField(
        "Drive ID", "qemu-disk-id", disk.drive_id, "e.g. hd0");
    addAdvancedField(
        "Additional -drive options", "qemu-disk-options", disk.drive_options,
        "e.g. cache=writeback,discard=unmap");
    addAdvancedField(
        "Controller device", "qemu-disk-controller", disk.controller_device,
        "e.g. virtio-scsi-pci,id=scsi0");
    addAdvancedField(
        "Drive device model", "qemu-disk-device-model", disk.device_model,
        "e.g. scsi-hd");
    addAdvancedField(
        "Drive device options", "qemu-disk-device-options",
        disk.device_options, "e.g. drive=hd0,bus=scsi0.0");
    advanced.appendChild(advancedOptions);
    var advancedHelp = document.createElement("p");
    advancedHelp.className = "plug-editor-help";
    advancedHelp.textContent =
        "Enter QEMU properties without -drive/-device prefixes. Controller devices are emitted once when shared by multiple drives.";
    advanced.appendChild(advancedHelp);
    row.appendChild(advanced);

    function updateConnectionOptions(selectedConnection) {
        connectionSelect.replaceChildren();
        [
            ["ide", "IDE / ATA"],
            ["sata", "SATA (AHCI)"],
            ["scsi", "SCSI"],
            ["usb", "USB"],
            ["virtio", "VirtIO"],
            ["custom", "Custom (advanced settings)"]
        ].forEach(function(data) {
            if (data[0] === "virtio" && typeSelect.value === "cdrom") return;
            var option = document.createElement("option");
            option.value = data[0];
            option.textContent = data[1];
            connectionSelect.appendChild(option);
        });
        connectionSelect.value = selectedConnection;
    }

    updateConnectionOptions(qemuDiskConnectionFromConfig(disk, diskType));
    advanced.hidden = connectionSelect.value !== "custom";
    connectionSelect.addEventListener("change", function() {
        advanced.hidden = connectionSelect.value !== "custom";
    });

    var actions = document.createElement("div");
    actions.className = "qemu-disk-actions";
    var deleteImageLabel = document.createElement("label");
    deleteImageLabel.className = "qemu-delete-disk-image-label";
    var deleteImageInput = document.createElement("input");
    deleteImageInput.className = "qemu-delete-disk-image";
    deleteImageInput.type = "checkbox";
    deleteImageLabel.appendChild(deleteImageInput);
    deleteImageLabel.appendChild(document.createTextNode(
        "Delete image and detach on save"));
    actions.appendChild(deleteImageLabel);
    var remove = document.createElement("button");
    remove.type = "button";
    remove.textContent = "Remove drive";
    remove.addEventListener("click", function() { qemuRemoveDiskRow(row); });
    actions.appendChild(remove);
    row.appendChild(actions);

    function updateDeleteImageField() {
        var option = imageSelect.options[imageSelect.selectedIndex];
        deleteImageLabel.hidden = typeSelect.value !== "disk" ||
            !option || option.dataset.canDelete !== "1";
        if (deleteImageLabel.hidden) deleteImageInput.checked = false;
    }

    function updateType() {
        var selectedType = typeSelect.value;
        if (selectedType !== diskType) {
            row.dataset.managed = "0";
            row.dataset.managedOwner = "";
            qemuPopulateDiskImages(row, selectedType, "", "");
            diskType = selectedType;
            var connection = connectionSelect.value;
            if (selectedType === "cdrom" && connection === "virtio") {
                connection = "ide";
            } else if (selectedType === "disk" && connection === "custom" &&
                !disk.drive_interface && !disk.device_model &&
                !disk.device_options && !disk.controller_device) {
                connection = "virtio";
            }
            updateConnectionOptions(connection);
            advanced.hidden = connectionSelect.value !== "custom";
        }
        updateImageFields();
        updateDeleteImageField();
    }
    function updateImageFields() {
        var creatingNew = typeSelect.value === "disk" &&
            imageSelect.value === qemuCreateNewDiskValue;
        sizeLabel.hidden = !creatingNew;
        formatLabel.hidden = typeSelect.value !== "disk" || !imageSelect.value;
    }
    typeSelect.addEventListener("change", updateType);
    imageSelect.addEventListener("change", function() {
        row.dataset.managed = "0";
        row.dataset.managedOwner = "";
        deleteImageInput.checked = false;
        if (typeSelect.value === "disk") {
            var selectedOption = imageSelect.options[imageSelect.selectedIndex];
            if (imageSelect.value === qemuCreateNewDiskValue) {
                formatSelect.value = "qcow2";
            } else if (selectedOption && selectedOption.dataset.format) {
                formatSelect.value = selectedOption.dataset.format;
            }
        }
        updateImageFields();
        updateDeleteImageField();
    });
    qemuPopulateDiskImages(row, diskType, disk.path || "", disk.format || "");
    updateType();
    document.getElementById("qemu-disk-editor").appendChild(row);
}

function qemuQueueDiskImageDeletion(name) {
    if (name && !qemuImagesToDelete.some(function(item) { return item.name === name; })) {
        qemuImagesToDelete.push({ name: name });
    }
}

function qemuRemoveDiskRow(row) {
    var image = row.querySelector(".qemu-disk-image");
    var option = image.options[image.selectedIndex];
    if (row.querySelector(".qemu-disk-type").value === "disk" &&
        option && option.value && option.dataset.canDelete === "1" &&
        row.querySelector(".qemu-delete-disk-image").checked) {
        qemuQueueDiskImageDeletion(option.dataset.name);
    }
    row.remove();
}

function qemuNextVncPort(exceptName) {
    var usedPorts = {};
    qemuMachines.forEach(function(machine) {
        if (machine.name === exceptName || !machine.config ||
            machine.config.display !== "vnc") return;
        usedPorts[machine.config.vnc_port || 5900] = true;
    });
    for (var port = 5900; port <= 5999; ++port) {
        if (!usedPorts[port]) return port;
    }
    return 5900;
}

function qemuNextCloneName(name) {
    var candidate = name + "-copy";
    var suffix = 2;
    while (qemuFind(candidate)) {
        candidate = name + "-copy-" + suffix;
        ++suffix;
    }
    return candidate;
}

function qemuCloneDiskName(vmName, diskIndex, sourceName) {
    var extensionIndex = sourceName.lastIndexOf(".");
    var extension = extensionIndex >= 0 ? sourceName.substring(extensionIndex) : "";
    var prefix = vmName.replace(/[^A-Za-z0-9_-]/g, "-")
        .replace(/-+/g, "-").substring(0, 80).replace(/-+$/g, "") || "vm";
    var base = prefix + "-disk-" + diskIndex;
    var candidate = base + extension;
    var suffix = 1;
    while (qemuDiskImages.some(function(image) { return image.name === candidate; })) {
        candidate = base + "-" + suffix + extension;
        ++suffix;
    }
    return candidate;
}

function qemuSetCloneInProgress(isCloning) {
    qemuCloneInProgress = isCloning;
    [
        "qemu-add", "qemu-reload", "qemu-edit", "qemu-clone", "qemu-start",
        "qemu-stop", "qemu-vnc", "qemu-delete"
    ].forEach(function(id) {
        var button = document.getElementById(id);
        if (isCloning) {
            button.dataset.qemuClonePreviousDisabled = button.disabled ? "1" : "0";
            button.disabled = true;
        } else if (button.dataset.qemuClonePreviousDisabled !== undefined) {
            button.disabled = button.dataset.qemuClonePreviousDisabled === "1";
            delete button.dataset.qemuClonePreviousDisabled;
        }
    });
}

function qemuClone() {
    var source = qemuFind(qemuSelectedName);
    if (!source || qemuCloneInProgress) return;
    var name = window.prompt("Name for the cloned virtual machine:",
        qemuNextCloneName(source.name));
    if (name === null) return;
    name = name.trim();
    if (!name || qemuFind(name)) {
        qemuSetStatus(name
            ? "A virtual machine with that name already exists."
            : "Enter a name for the cloned virtual machine.", true);
        return;
    }
    var keepMacAddresses = window.confirm(
        "Keep the source virtual machine's MAC addresses? Choose Cancel to assign new addresses.");
    if (qemuMachines.some(function(machine) { return machine.running; })) {
        qemuSetStatus("Stop all virtual machines before cloning disks.", true);
        return;
    }

    var cloneConfig = JSON.parse(JSON.stringify(source.config || {}));
    cloneConfig.name = name;
    if (cloneConfig.display === "vnc") {
        var availablePort = false;
        for (var port = 5900; port <= 5999; ++port) {
            if (!qemuMachines.some(function(machine) {
                return machine.config && machine.config.display === "vnc" &&
                    (machine.config.vnc_port || 5900) === port;
            })) {
                availablePort = true;
                break;
            }
        }
        if (!availablePort) {
            qemuSetStatus("No unused VNC port is available for the clone.", true);
            return;
        }
        cloneConfig.vnc_port = qemuNextVncPort(name);
    }
    var networks = cloneConfig.networkInterfaces || [];
    if (!keepMacAddresses) {
        var usedMacAddresses = qemuCollectUsedMacAddresses("");
        for (var networkIndex = 0; networkIndex < networks.length; ++networkIndex) {
            var network = networks[networkIndex];
            if (!network.macAddress) continue;
            var newMacAddress = qemuNextMacAddress(usedMacAddresses);
            if (!newMacAddress) {
                qemuSetStatus("Could not assign a unique MAC address to the clone.", true);
                return;
            }
            network.macAddress = newMacAddress;
        }
    }

    var disks = cloneConfig.diskImages || [];
    var copyByPath = Object.create(null);
    var copies = [];
    for (var diskIndex = 0; diskIndex < disks.length; ++diskIndex) {
        var disk = disks[diskIndex];
        if (disk.device === "cdrom") continue;
        var sourceImage = qemuDiskImages.find(function(image) {
            return image.path === disk.path;
        });
        if (!sourceImage) {
            qemuSetStatus("Could not find disk image " +
                (disk.name || disk.path || "") +
                " in the configured VM disk folder; no clone was created.", true);
            return;
        }
        var copy = copyByPath[disk.path];
        if (!copy) {
            copy = {
                sourceName: sourceImage.name,
                name: qemuCloneDiskName(name, diskIndex, sourceImage.name),
                format: sourceImage.format,
                path: disk.path.substring(0, disk.path.lastIndexOf("/") + 1)
            };
            copyByPath[disk.path] = copy;
            copies.push(copy);
        }
        disk.path = copy.path + copy.name;
        disk.name = copy.name;
        disk.managed = 1;
        disk.managed_owner = name;
    }

    qemuSetCloneInProgress(true);
    var createdCopies = [];
    function finishCloneFailure(message) {
        var cleanupFailed = false;
        function removeNext(index) {
            if (index >= createdCopies.length) {
                qemuSetCloneInProgress(false);
                qemuSetStatus(message + (cleanupFailed
                    ? " Some copied disk images could not be removed; check the disk folder."
                    : ""), true);
                return;
            }
            qemuRequest("delete/disk", { name: createdCopies[index] },
                function() {
                    qemuDiskImages = qemuDiskImages.filter(function(image) {
                        return image.name !== createdCopies[index];
                    });
                    removeNext(index + 1);
                },
                function() {
                    cleanupFailed = true;
                    removeNext(index + 1);
                });
        }
        removeNext(0);
    }
    function saveClone() {
        var machines = qemuMachines.map(function(machine) {
            return machine.config;
        });
        machines.push(cloneConfig);
        qemuSetStatus("Saving cloned virtual machine...", false);
        qemuRequest("set/qemu", { machines: machines }, function() {
            qemuSetCloneInProgress(false);
            qemuSelectedName = name;
            qemuSetStatus("Virtual machine cloned successfully.", false);
            qemuLoad(true, true);
        }, function() {
            finishCloneFailure("Could not save the cloned virtual machine.");
        });
    }
    function copyNext(index) {
        if (index >= copies.length) {
            saveClone();
            return;
        }
        var copy = copies[index];
        qemuSetStatus("Copying virtual disk " + (index + 1) + " of " +
            copies.length + "...", false);
        qemuRequest("copy/disk", {
            name: copy.sourceName,
            new_name: copy.name
        }, function(response) {
            var requestedPath = copy.path + copy.name;
            var copiedName = response.name || copy.name;
            copy.name = copiedName;
            createdCopies.push(copiedName);
            disks.forEach(function(disk) {
                if (disk.path !== requestedPath) return;
                disk.path = copy.path + copiedName;
                disk.name = copiedName;
                disk.managed = 1;
                disk.managed_owner = name;
            });
            qemuDiskImages.push({
                name: copiedName,
                path: copy.path + copiedName,
                format: copy.format,
                can_delete: 1
            });
            copyNext(index + 1);
        }, function() {
            finishCloneFailure("Could not copy a virtual disk. Ensure all VMs are stopped and the disk folder is writable.");
        });
    }
    copyNext(0);
}

function qemuUpdateDisplayFields() {
    var mode = document.getElementById("qemu-display").value;
    var remote = mode === "vnc-remote-password" || mode === "vnc-remote-open";
    document.getElementById("qemu-vnc-port-field").hidden =
        mode === "none";
    document.getElementById("qemu-vnc-password-field").hidden =
        mode !== "vnc-remote-password";
    document.getElementById("qemu-vnc-password-hint").textContent =
        document.getElementById("qemu-vnc-password").dataset.configured === "1"
            ? "Leave blank to keep the current password."
            : "VNC passwords are limited to 8 characters.";
    var warning = document.getElementById("qemu-vnc-warning");
    warning.hidden = !remote;
    warning.textContent = mode === "vnc-remote-open"
        ? "Remote VNC is unencrypted and open to anyone who can reach this port."
        : "Remote VNC is unencrypted; use a trusted network or VPN.";
}

function qemuShowEditor(machine) {
    qemuRequest("get/qemu/architectures", {}, function(response) {
        qemuPopulateEditor(machine, response.architectures);
    });
}

function qemuUpdateMachineDescription() {
    var select = document.getElementById("qemu-machine");
    var selected = select.options[select.selectedIndex];
    document.getElementById("qemu-machine-description").textContent =
        selected ? selected.dataset.description || "" : "";
}

function qemuLoadMachineOptions(architecture, preferredMachine) {
    var select = document.getElementById("qemu-machine");
    var description = document.getElementById("qemu-machine-description");
    var loadId = ++qemuMachineLoadId;
    select.replaceChildren();
    select.disabled = true;
    description.textContent = "";
    if (!architecture) {
        var chooseArchitecture = document.createElement("option");
        chooseArchitecture.value = "";
        chooseArchitecture.textContent = "Select an architecture first";
        select.appendChild(chooseArchitecture);
        return;
    }
    var loading = document.createElement("option");
    loading.value = "";
    loading.textContent = "Loading machine types...";
    select.appendChild(loading);

    function addOption(machineName, machineDescription, isDefault) {
        var option = document.createElement("option");
        option.value = machineName;
        option.dataset.description = machineDescription +
            (isDefault ? " (default)" : "");
        option.textContent = machineName + " - " + option.dataset.description;
        select.appendChild(option);
    }

    function addConfiguredMachine() {
        if (preferredMachine && !Array.prototype.some.call(
            select.options, function(option) {
                return option.value === preferredMachine;
            })) {
            addOption(preferredMachine,
                "Configured machine type is not available", false);
        }
    }

    qemuRequest("get/qemu/machines", { architecture: architecture }, function(response) {
        if (loadId !== qemuMachineLoadId ||
            document.getElementById("qemu-architecture").value !== architecture) return;
        select.replaceChildren();
        var machines = Array.isArray(response.machines) ? response.machines : [];
        machines.forEach(function(machine) {
            if (!machine || !machine.name) return;
            addOption(machine.name, machine.description || "",
                !!machine.isDefault);
        });
        addConfiguredMachine();
        if (select.options.length === 0) {
            var unavailable = document.createElement("option");
            unavailable.value = "";
            unavailable.textContent = "No machine types are available";
            select.appendChild(unavailable);
        }
        select.disabled = select.options.length === 0 ||
            (select.options.length === 1 && !select.options[0].value);
        select.value = preferredMachine &&
            Array.prototype.some.call(select.options, function(option) {
                return option.value === preferredMachine;
            }) ? preferredMachine : (select.options[0].value || "");
        qemuUpdateMachineDescription();
    }, function() {
        if (loadId !== qemuMachineLoadId ||
            document.getElementById("qemu-architecture").value !== architecture) return;
        select.replaceChildren();
        addConfiguredMachine();
        if (select.options.length === 0) {
            var unavailable = document.createElement("option");
            unavailable.value = "";
            unavailable.textContent = "Could not load machine types";
            select.appendChild(unavailable);
        } else {
            select.disabled = false;
            select.value = preferredMachine;
        }
        qemuUpdateMachineDescription();
        description.textContent += (description.textContent ? " " : "") +
            "Could not load available machine types for this architecture.";
    });
}

function qemuPopulateEditor(machine, architectures) {
    var config = machine && machine.config ? machine.config : {};
    var architectureSelect = document.getElementById("qemu-architecture");
    var architecture = qemuArchitecture(config);
    architectureSelect.replaceChildren();
    (Array.isArray(architectures) ? architectures : []).forEach(function(item) {
        var option = document.createElement("option");
        option.value = item;
        option.textContent = item;
        architectureSelect.appendChild(option);
    });
    if (machine && !Array.prototype.some.call(architectureSelect.options, function(option) {
        return option.value === architecture;
    })) {
        var configuredArchitecture = document.createElement("option");
        configuredArchitecture.value = architecture;
        configuredArchitecture.textContent = architecture + " (configured, not installed)";
        architectureSelect.appendChild(configuredArchitecture);
    }
    if (architectureSelect.options.length === 0) {
        var unavailableArchitecture = document.createElement("option");
        unavailableArchitecture.value = "";
        unavailableArchitecture.textContent =
            "No executable QEMU system binaries found in /usr/bin";
        architectureSelect.appendChild(unavailableArchitecture);
    }
    document.getElementById("qemu-original-name").value = machine ? machine.name : "";
    document.getElementById("qemu-name").value = config.name || "";
    architectureSelect.value = machine
        ? architecture
        : (Array.prototype.some.call(architectureSelect.options, function(option) {
            return option.value === "x86_64";
        }) ? "x86_64" : (architectureSelect.options[0].value || ""));
    qemuLoadMachineOptions(architectureSelect.value, config.machine || "");
    document.getElementById("qemu-cores").value = config.cores || 2;
    var memoryValue = config.memory || 2048;
    document.getElementById("qemu-memory").value = memoryValue;
    document.getElementById("qemu-memory-preset").value =
        String(memoryValue);
    document.getElementById("qemu-kvm-enabled").checked =
        !!Number(config.kvm_enabled);
    document.getElementById("qemu-start-on-application-start").checked =
        !!config.start_on_application_start;
    var keepRunningInput = document.getElementById("qemu-keep-running-on-exit");
    keepRunningInput.checked = !!config.keep_running_on_exit;
    keepRunningInput.disabled = !!(machine && machine.running);
    document.getElementById("qemu-restart-on-failure").checked =
        !!config.restart_on_failure;
    var displayMode = config.display === "none" ? "none" :
        (Number(config.vnc_remote)
            ? (config.vnc_password_id
                ? "vnc-remote-password" : "vnc-remote-open")
            : "vnc-local");
    document.getElementById("qemu-display").value = displayMode;
    document.getElementById("qemu-vnc-port").value =
        config.vnc_port || qemuNextVncPort(machine ? machine.name : "");
    var passwordInput = document.getElementById("qemu-vnc-password");
    passwordInput.value = "";
    passwordInput.dataset.configured = config.vnc_password_id ? "1" : "0";
    qemuImagesToDelete = [];
    var networkEditor = document.getElementById("qemu-network-editor");
    networkEditor.replaceChildren();
    var networks = config.networkInterfaces || [];
    networks.forEach(function(network) { qemuAddNetworkRow(network); });
    qemuAssignMissingMacAddresses();
    var diskEditor = document.getElementById("qemu-disk-editor");
    diskEditor.replaceChildren();
    (config.diskImages || []).forEach(qemuAddDiskRow);
    qemuUpdateDisplayFields();
    document.getElementById("qemu-editor").hidden = false;
    document.getElementById("qemu-name").focus();
}

function qemuHideEditor() {
    document.getElementById("qemu-editor").hidden = true;
}

function qemuSetFormSaving(isSaving) {
    var controls = document.querySelectorAll(
        "#qemu-form button, #qemu-form input, #qemu-form select, #qemu-form textarea");
    Array.prototype.forEach.call(controls, function(control) {
        if (isSaving) {
            control.dataset.qemuSavePreviousDisabled = control.disabled ? "1" : "0";
            control.disabled = true;
        } else if (control.dataset.qemuSavePreviousDisabled !== undefined) {
            control.disabled = control.dataset.qemuSavePreviousDisabled === "1";
            delete control.dataset.qemuSavePreviousDisabled;
        }
    });
}

function qemuControl(action) {
    var machine = qemuFind(qemuSelectedName);
    if (!machine) return;
    if (action === "stop" &&
        !window.confirm("Stop virtual machine \"" + machine.name + "\"?")) return;

    qemuSetStatus((action === "start" ? "Starting " : "Stopping ") +
        machine.name + "...", false);
    qemuRequest(action + "/qemu", { name: machine.name }, function() {
        qemuSetStatus("Virtual machine " +
            (action === "start" ? "started." : "stopped."), false);
        qemuLoad(true, false);
    });
}

function qemuDelete() {
    var machine = qemuFind(qemuSelectedName);
    if (!machine || !window.confirm("Delete virtual machine \"" +
        machine.name + "\"?")) return;

    var machines = qemuMachines
        .filter(function(item) { return item.name !== machine.name; })
        .map(function(item) { return item.config; });
    qemuSetStatus("Deleting " + machine.name + "...", false);
    qemuRequest("set/qemu", { machines: machines }, function() {
        qemuSelectedName = "";
        document.getElementById("qemu-detail").hidden = true;
        qemuHideEditor();
        qemuSetStatus("Virtual machine deleted.", false);
        qemuLoad(true, false);
    });
}

function qemuSave(event) {
    event.preventDefault();
    if (qemuSaveInProgress) return;
    qemuAssignMissingMacAddresses();
    var originalName = document.getElementById("qemu-original-name").value;
    var name = document.getElementById("qemu-name").value.trim();
    var cores = Number(document.getElementById("qemu-cores").value);
    var memory = Number(document.getElementById("qemu-memory").value);
    var displayMode = document.getElementById("qemu-display").value;
    var display = displayMode === "none" ? "none" : "vnc";
    var vncRemote = displayMode === "vnc-remote-password" ||
        displayMode === "vnc-remote-open";
    var vncPasswordRequired = displayMode === "vnc-remote-password";
    var vncPassword = document.getElementById("qemu-vnc-password").value;
    var vncPort = Number(document.getElementById("qemu-vnc-port").value);
    if (!name || !Number.isInteger(cores) || cores < 1 || cores > 256 ||
        !Number.isInteger(memory) || memory < 64 || memory > 1048576) {
        qemuSetStatus("Enter a name, 1-256 cores, and 64-1048576 MB of memory.", true);
        return;
    }

    var networkInterfaces = [];
    var usedMacAddresses = qemuCollectUsedMacAddresses(originalName);
    var networkRows = document.querySelectorAll(
        "#qemu-network-editor .qemu-network-row");
    var hasNoNetwork = false;
    for (var networkIndex = 0; networkIndex < networkRows.length; ++networkIndex) {
        var networkRow = networkRows[networkIndex];
        var networkType = networkRow.querySelector(".qemu-network-type").value;
        var network = { idx: networkInterfaces.length };
        if (networkType === "none") {
            hasNoNetwork = true;
            network.type = "custom";
            network.additional_args = "-nic none";
        } else if (networkType === "vdeswitch") {
            var switchName = networkRow.querySelector(".qemu-network-switch").value;
            if (!switchName || !qemuSwitches.some(function(item) {
                return item.name === switchName;
            })) {
                qemuSetStatus("Select a configured VDE switch for every VDE interface.", true);
                return;
            }
            network.type = "vdeswitch";
            network.switch_name = switchName;
        } else if (networkType === "tap") {
            var tapName = networkRow.querySelector(".qemu-network-tap").value.trim();
            if (!tapName) {
                qemuSetStatus("Enter a TAP interface name.", true);
                return;
            }
            network.type = "tap";
            network.ifname = tapName;
        } else {
            network.type = "user";
        }
        if (networkType !== "none") {
            network.model = networkRow.querySelector(".qemu-network-model").value;
            var macAddress = networkRow.querySelector(".qemu-network-mac")
                .value.trim().toLowerCase();
            if (!/^([0-9a-f]{2}:){5}[0-9a-f]{2}$/.test(macAddress)) {
                qemuSetStatus("Enter a valid MAC address for every network interface.", true);
                return;
            }
            if (usedMacAddresses[macAddress]) {
                qemuSetStatus("Each network interface must have a unique, unused MAC address.", true);
                return;
            }
            usedMacAddresses[macAddress] = true;
            network.macAddress = macAddress;
        }
        networkInterfaces.push(network);
    }
    if (hasNoNetwork && networkInterfaces.length > 1) {
        qemuSetStatus("No network cannot be combined with other interfaces.", true);
        return;
    }

    var diskImages = [];
    var diskCreations = [];
    var diskRows = document.querySelectorAll("#qemu-disk-editor .qemu-disk-row");
    var displayedDiskImages = Object.create(null);
    var checkedDiskImages = Object.create(null);
    for (var rowIndex = 0; rowIndex < diskRows.length; ++rowIndex) {
        var currentRow = diskRows[rowIndex];
        var currentOption = currentRow.querySelector(".qemu-disk-image")
            .options[currentRow.querySelector(".qemu-disk-image").selectedIndex];
        if (currentRow.querySelector(".qemu-disk-type").value !== "disk" ||
            !currentOption || currentOption.dataset.canDelete !== "1") continue;
        var currentName = currentOption.dataset.name;
        displayedDiskImages[currentName] = true;
        if (currentRow.querySelector(".qemu-delete-disk-image").checked) {
            checkedDiskImages[currentName] = true;
        }
    }
    qemuImagesToDelete = qemuImagesToDelete.filter(function(image) {
        return !displayedDiskImages[image.name] || checkedDiskImages[image.name];
    });
    for (var diskIndex = 0; diskIndex < diskRows.length; ++diskIndex) {
        var diskRow = diskRows[diskIndex];
        var diskType = diskRow.querySelector(".qemu-disk-type").value;
        var imageSelect = diskRow.querySelector(".qemu-disk-image");
        var imagePath = imageSelect.value;
        var imageOption = imageSelect.options[imageSelect.selectedIndex];
        var deleteImage = diskRow.querySelector(".qemu-delete-disk-image").checked;
        var connection = diskRow.querySelector(".qemu-disk-connection").value;
        var driveSettings;
        if (connection === "custom") {
            driveSettings = { connection: connection };
            [
                ["drive_interface", ".qemu-disk-interface"],
                ["drive_id", ".qemu-disk-id"],
                ["drive_options", ".qemu-disk-options"],
                ["controller_device", ".qemu-disk-controller"],
                ["device_model", ".qemu-disk-device-model"],
                ["device_options", ".qemu-disk-device-options"]
            ].forEach(function(setting) {
                var value = diskRow.querySelector(setting[1]).value.trim();
                if (value) driveSettings[setting[0]] = value;
            });
        } else {
            driveSettings = qemuDiskConnectionSettings(
                connection, diskType, diskImages.length);
        }
        if (driveSettings.device_options && !driveSettings.device_model) {
            qemuSetStatus("Enter a drive device model when configuring device options.", true);
            return;
        }
        if (diskType === "disk" && imagePath === qemuCreateNewDiskValue) {
            var sizeMatch = /^([0-9]+)\s*([mMgG]?)$/.exec(
                diskRow.querySelector(".qemu-disk-size").value.trim());
            var sizeValue = sizeMatch ? Number(sizeMatch[1]) : 0;
            var sizeUnit = sizeMatch && sizeMatch[2]
                ? sizeMatch[2].toUpperCase() : "G";
            if (!Number.isSafeInteger(sizeValue) || sizeValue < 1 ||
                (sizeUnit === "M" && sizeValue > 1048576) ||
                (sizeUnit === "G" && sizeValue > 1024)) {
                qemuSetStatus("Enter a disk size from 1M to 1024G, such as 512M or 4G.", true);
                return;
            }
            var configIndex = diskImages.length;
            diskCreations.push({
                row: diskRow,
                diskIndex: configIndex,
                configIndex: configIndex,
                size: sizeValue + sizeUnit,
                format: diskRow.querySelector(".qemu-disk-format").value
            });
            diskImages.push(Object.assign(
                { idx: configIndex, name: "" }, driveSettings));
            continue;
        }
        if (diskType === "disk" && imageOption &&
            imageOption.dataset.canDelete === "1") {
            if (deleteImage) {
                qemuQueueDiskImageDeletion(imageOption.dataset.name);
                continue;
            }
        }
        if (!imagePath || !imageOption) {
            qemuSetStatus("Choose an image for every configured disk drive.", true);
            return;
        }
        var disk = Object.assign({
            idx: diskImages.length,
            path: imagePath,
            name: imageOption.dataset.name || imageOption.textContent,
            device: diskType === "cdrom" ? "cdrom" : "virtio",
            format: diskType === "cdrom" ? "raw" :
                (diskRow.querySelector(".qemu-disk-format").value ||
                    imageOption.dataset.format ||
                    qemuDiskFormatFromName(imageOption.dataset.name || imagePath) ||
                    "raw")
        }, driveSettings);
        if (diskType === "disk" && diskRow.dataset.managed === "1") {
            disk.managed = 1;
            disk.managed_owner = diskRow.dataset.managedOwner;
        }
        diskImages.push(disk);
    }
    if (qemuImagesToDelete.some(function(image) {
        return diskImages.some(function(disk) { return disk.name === image.name; });
    })) {
        qemuSetStatus("Remove all drives using an image before deleting its file.", true);
        return;
    }

    if (display !== "none" &&
        (!Number.isInteger(vncPort) || vncPort < 5900 || vncPort > 5999 ||
            qemuMachines.some(function(machine) {
                return machine.name !== originalName &&
                    machine.config.display === "vnc" &&
                    (machine.config.vnc_port || 5900) === vncPort;
            }))) {
        qemuSetStatus("Choose an unused VNC port between 5900 and 5999.", true);
        return;
    }
    var existingMachine = originalName ? qemuFind(originalName) : null;
    if (vncPasswordRequired &&
        (vncPassword
            ? !/^[\x20-\x7e]{1,8}$/.test(vncPassword)
            : !(existingMachine && existingMachine.config &&
                existingMachine.config.vnc_password_id))) {
        qemuSetStatus("Enter a VNC password of 1-8 printable ASCII characters, or leave it blank to keep the current password.", true);
        return;
    }

    var current = originalName ? qemuFind(originalName) : null;
    var config = Object.assign({}, current && current.config ? current.config : {});
    var selectedArchitecture = document.getElementById("qemu-architecture").value;
    var selectedMachine = document.getElementById("qemu-machine").value;
    if (!selectedMachine) {
        qemuSetStatus("Select a machine type for the selected architecture.", true);
        return;
    }
    if (current && qemuArchitecture(current.config) !== selectedArchitecture) {
        delete config.cmd;
    }
    delete config.videodev;
    config.name = name;
    config.architecture = selectedArchitecture;
    config.machine = selectedMachine;
    config.cores = cores;
    config.memory = memory;
    config.kvm_enabled =
        document.getElementById("qemu-kvm-enabled").checked ? 1 : 0;
    config.start_on_application_start =
        document.getElementById("qemu-start-on-application-start").checked ? 1 : 0;
    config.keep_running_on_exit =
        document.getElementById("qemu-keep-running-on-exit").checked ? 1 : 0;
    config.restart_on_failure =
        document.getElementById("qemu-restart-on-failure").checked ? 1 : 0;
    config.display = display;
    config.vnc_port = vncPort;
    config.vnc_remote = vncRemote ? 1 : 0;
    delete config.vnc_password;
    if (vncPasswordRequired) {
        if (vncPassword) config.vnc_password = vncPassword;
    } else {
        delete config.vnc_password_id;
    }
    config.networkInterfaces = networkInterfaces;
    config.diskImages = diskImages;

    var machines = [];
    var replaced = false;
    qemuMachines.forEach(function(machine) {
        if (machine.name === originalName) {
            machines.push(config);
            replaced = true;
        } else {
            machines.push(machine.config);
        }
    });
    if (!replaced) machines.push(config);

    var wasRunning = !!(current && current.running);
    qemuSaveInProgress = true;
    qemuSetFormSaving(true);
    function finishSave() {
        qemuSaveInProgress = false;
        qemuSetFormSaving(false);
    }
    function saveConfiguration() {
        qemuSetStatus("Saving virtual machine configuration...", false);
        qemuRequest("set/qemu", {
            machines: machines,
            delete_images: qemuImagesToDelete
        }, function() {
            finishSave();
            qemuSelectedName = name;
            qemuHideEditor();
            qemuSetStatus(wasRunning
                ? "Configuration saved. Stop and start the running VM to apply changes."
                : "Configuration saved.", false);
            qemuLoad(true, qemuImagesToDelete.length > 0 || name !== originalName);
        }, finishSave);
    }
    function createNextDisk(creationIndex) {
        if (creationIndex >= diskCreations.length) {
            saveConfiguration();
            return;
        }
        var creation = diskCreations[creationIndex];
        qemuSetStatus("Creating disk " + (creationIndex + 1) + " of " +
            diskCreations.length + " (" + creation.size + " " +
            creation.format + ")...", false);
        qemuRequest("create/qemu/disk", {
            vm_name: name,
            disk_index: creation.diskIndex,
            size: creation.size,
            format: creation.format
        }, function(response) {
            var disk = response.disk;
            if (!disk || !disk.path) {
                qemuSetStatus("The server did not return the created disk image.", true);
                finishSave();
                return;
            }
            var diskConfig = Object.assign({}, diskImages[creation.configIndex], {
                idx: creation.configIndex,
                path: disk.path,
                name: disk.name || disk.path.split("/").pop(),
                device: "virtio",
                format: disk.format || creation.format,
                managed: 1,
                managed_owner: disk.managed_owner || name
            });
            diskImages[creation.configIndex] = diskConfig;
            qemuDiskImages.push({
                name: diskConfig.name,
                path: diskConfig.path,
                format: diskConfig.format,
                can_delete: 1
            });
            creation.row.dataset.managed = "1";
            creation.row.dataset.managedOwner = diskConfig.managed_owner;
            qemuPopulateDiskImages(
                creation.row, "disk", diskConfig.path, diskConfig.format);
            creation.row.querySelector(".qemu-delete-disk-image-label").hidden = false;
            createNextDisk(creationIndex + 1);
        }, finishSave);
    }
    createNextDisk(0);
}

$(document).ready(function() {
    loadMenu();
    document.getElementById("qemu-add").addEventListener("click", function() {
        qemuShowEditor(null);
    });
    document.getElementById("qemu-reload").addEventListener("click", function() {
        qemuLoad(false, true);
    });
    document.getElementById("qemu-edit").addEventListener("click", function() {
        var selected = qemuFind(qemuSelectedName);
        if (selected) qemuShowEditor(selected);
    });
    document.getElementById("qemu-clone").addEventListener("click", qemuClone);
    document.getElementById("qemu-start").addEventListener("click", function() {
        qemuControl("start");
    });
    document.getElementById("qemu-stop").addEventListener("click", function() {
        qemuControl("stop");
    });
    document.getElementById("qemu-vnc").addEventListener("click", function() {
        if (!qemuSelectedName) return;
        window.open("vnc.html?name=" + encodeURIComponent(qemuSelectedName),
            "_blank", "noopener");
    });
    document.getElementById("qemu-delete").addEventListener("click", qemuDelete);
    document.getElementById("qemu-close-detail").addEventListener("click", qemuHideDetails);
    document.getElementById("qemu-cancel").addEventListener("click", qemuHideEditor);
    document.getElementById("qemu-add-network").addEventListener("click", function() {
        qemuAddNetworkRow({ type: "user" });
        qemuAssignMissingMacAddresses();
    });
    document.getElementById("qemu-add-disk").addEventListener("click", function() {
        qemuAddDiskRow({ device: "virtio" });
    });
    document.getElementById("qemu-memory-preset").addEventListener("change", function() {
        if (this.value) document.getElementById("qemu-memory").value = this.value;
    });
    document.getElementById("qemu-memory").addEventListener("input", function() {
        document.getElementById("qemu-memory-preset").value = "";
    });
    document.getElementById("qemu-architecture").addEventListener("change", function() {
        qemuLoadMachineOptions(this.value, "");
    });
    document.getElementById("qemu-machine").addEventListener("change",
        qemuUpdateMachineDescription);
    document.getElementById("qemu-display").addEventListener("change", qemuUpdateDisplayFields);
    document.getElementById("qemu-form").addEventListener("submit", qemuSave);
    qemuLoad(false, true);
    window.setInterval(function() { qemuLoad(true, false); }, 2000);
});
