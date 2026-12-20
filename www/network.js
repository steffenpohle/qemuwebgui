var networkSwitches = [];
var networkMachines = null;
var networkMachinesLoadFailed = false;
var networkSelectedName = "";

function networkSetStatus(message, isError) {
    var status = document.getElementById("network-status");
    if (!status) return;
    status.textContent = message;
    status.className = "status-text" + (isError ? " status-error" : "");
}

function networkRequest(url, data, onSuccess, onFailure, failureMessage) {
    $.ajax({
        type: "POST",
        url: url,
        data: JSON.stringify(data || {}),
        contentType: "application/json",
        dataType: "json",
        success: function(response) {
            if (!response || response.result === "error") {
                networkSetStatus(response && response.message
                    ? response.message
                    : (failureMessage || "The VDE switch operation failed."), true);
                if (onFailure) onFailure();
                return;
            }
            onSuccess(response);
        },
        error: function() {
            networkSetStatus(failureMessage || "Could not contact the server.", true);
            if (onFailure) onFailure();
        }
    });
}

function networkLoadMachines() {
    networkMachines = null;
    networkMachinesLoadFailed = false;
    networkRenderMachineUsers(networkSelectedName);
    networkRequest("get/qemu", {}, function(response) {
        networkMachines = Array.isArray(response.machines) ? response.machines : [];
        networkRenderMachineUsers(networkSelectedName);
    }, function() {
        networkMachinesLoadFailed = true;
        networkRenderMachineUsers(networkSelectedName);
    }, "Could not load virtual machines.");
}

function networkLoad(preserveStatus) {
    networkRequest("get/vdeswitch", {}, function(response) {
        networkSwitches = Array.isArray(response.switches) ? response.switches : [];
        networkRenderList();
        if (networkSelectedName) {
            var selected = networkFind(networkSelectedName);
            if (selected) networkShowDetails(selected);
            else networkHideDetails();
        }
        if (!preserveStatus) networkSetStatus("", false);
    });
}

function networkFind(name) {
    return networkSwitches.find(function(item) { return item.name === name; }) || null;
}

function networkRenderList() {
    var list = document.getElementById("network-list");
    list.replaceChildren();
    if (networkSwitches.length === 0) {
        var empty = document.createElement("p");
        empty.className = "empty-state";
        empty.textContent = "No VDE switches configured.";
        list.appendChild(empty);
        return;
    }

    networkSwitches.forEach(function(networkSwitch) {
        var button = document.createElement("button");
        button.type = "button";
        button.className = "switch-list-item";
        button.setAttribute("aria-pressed",
            networkSwitch.name === networkSelectedName ? "true" : "false");

        var name = document.createElement("span");
        name.className = "switch-list-name";
        name.textContent = networkSwitch.name;
        var status = document.createElement("span");
        status.className = "process-status" + (networkSwitch.running ? " is-running" : "");
        status.textContent = networkSwitch.running ? "Running" : "Stopped";
        button.appendChild(name);
        button.appendChild(status);
        button.addEventListener("click", function() {
            networkSelectedName = networkSwitch.name;
            networkRenderList();
            networkShowDetails(networkSwitch);
        });
        list.appendChild(button);
    });
}

function networkAddOutput(container, title, value) {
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

function networkRenderMachineUsers(switchName) {
    var container = document.getElementById("network-vms");
    if (!container) return;
    container.replaceChildren();

    var message = document.createElement("p");
    message.className = "empty-state";
    if (networkMachinesLoadFailed) {
        message.textContent = "Could not load virtual machines.";
        container.appendChild(message);
        return;
    }
    if (!networkMachines) {
        message.textContent = "Loading virtual machines...";
        container.appendChild(message);
        return;
    }

    var machines = networkMachines.filter(function(machine) {
        var interfaces = machine.config && machine.config.networkInterfaces || [];
        return interfaces.some(function(network) {
            if (network.type !== "vdeswitch") return false;
            var name = network.switch_name || "";
            if (!name && network.ifname) name = network.ifname.split("/").pop();
            return name === switchName;
        });
    });
    if (machines.length === 0) {
        message.textContent = "No virtual machines use this switch.";
        container.appendChild(message);
        return;
    }

    var list = document.createElement("ul");
    machines.forEach(function(machine) {
        var item = document.createElement("li");
        item.textContent = machine.name;
        list.appendChild(item);
    });
    container.appendChild(list);
}

function networkShowDetails(networkSwitch) {
    document.getElementById("network-detail").hidden = false;
    document.getElementById("network-detail-heading").textContent =
        "Switch status: " + networkSwitch.name;
    var switchStatus = document.getElementById("network-switch-status");
    switchStatus.textContent = networkSwitch.running ? "Running" : "Stopped";
    switchStatus.className = "process-status" + (networkSwitch.running ? " is-running" : "");
    var exitCode = document.getElementById("network-switch-exit-code");
    exitCode.textContent = networkSwitch.exitCode >= 0 ? networkSwitch.exitCode : "Not available";
    document.getElementById("network-auto-start").textContent =
        networkSwitch.config && networkSwitch.config.start_on_application_start
            ? "Enabled" : "Disabled";
    networkRenderMachineUsers(networkSwitch.name);
    var restartCount = Number(networkSwitch.restartCount) || 0;
    document.getElementById("network-restart-summary").textContent =
        networkSwitch.config && networkSwitch.config.restart_on_failure
            ? (!networkSwitch.running && restartCount >= 5
                ? "Limit reached; manual start required (5/5)"
                : restartCount + "/5 attempts")
            : "Disabled";
    document.getElementById("network-start").disabled = !!networkSwitch.running;
    document.getElementById("network-stop").disabled = !networkSwitch.running;

    var plugs = document.getElementById("network-plugs");
    plugs.replaceChildren();
    if (!networkSwitch.plugs || networkSwitch.plugs.length === 0) {
        var noPlugs = document.createElement("p");
        noPlugs.className = "empty-state";
        noPlugs.textContent = "No plugs configured.";
        plugs.appendChild(noPlugs);
    } else {
        var table = document.createElement("table");
        var header = table.createTHead().insertRow();
        ["Name", "Connection", "Status", "Exit code", "Actions"].forEach(function(label) {
            var cell = document.createElement("th");
            cell.scope = "col";
            cell.textContent = label;
            header.appendChild(cell);
        });
        var body = table.createTBody();
        networkSwitch.plugs.forEach(function(plug) {
            var row = body.insertRow();
            row.insertCell().textContent = plug.name;
            var plugSummary = "";
            if (plug.config) {
                if (plug.config.type === "local_pair") {
                    plugSummary = "Local link to " + (plug.config.peer_switch || "");
                } else if (plug.config.type === "ssh_tunnel") {
                    plugSummary = "SSH: " + (plug.config.ssh_user || "") + "@" +
                        (plug.config.ssh_host || "");
                } else if (plug.config.type === "vde_plug2tap") {
                    plugSummary = "VDE to TAP: " + (plug.config.tap_interface || "");
                } else {
                    plugSummary = plug.config.cmd || "Custom dpipe";
                }
            }
            row.insertCell().textContent = plugSummary;
            var statusCell = row.insertCell();
            statusCell.textContent = plug.running ? "Running" : "Stopped";
            statusCell.className = "process-status" + (plug.running ? " is-running" : "");
            row.insertCell().textContent =
                plug.exitCode >= 0 ? plug.exitCode : "Not available";
            var actionsCell = row.insertCell();
            var plugStart = document.createElement("button");
            plugStart.type = "button";
            plugStart.textContent = "Start";
            plugStart.disabled = !!plug.running || !networkSwitch.running;
            plugStart.addEventListener("click", function() {
                networkControlPlug("start", plug.name);
            });
            var plugStop = document.createElement("button");
            plugStop.type = "button";
            plugStop.textContent = "Stop";
            plugStop.disabled = !plug.running;
            plugStop.addEventListener("click", function() {
                networkControlPlug("stop", plug.name);
            });
            actionsCell.appendChild(plugStart);
            actionsCell.appendChild(plugStop);
        });
        plugs.appendChild(table);
    }

    var output = document.getElementById("network-output");
    output.replaceChildren();
    networkAddOutput(output, "Switch stdout", networkSwitch.stdout);
    networkAddOutput(output, "Switch stderr", networkSwitch.stderr);
    (networkSwitch.plugs || []).forEach(function(plug) {
        networkAddOutput(output, plug.name + " stdout", plug.stdout);
        networkAddOutput(output, plug.name + " stderr", plug.stderr);
    });
}

function networkHideDetails() {
    networkSelectedName = "";
    document.getElementById("network-detail").hidden = true;
    networkRenderList();
}

function networkControlSwitch(action, confirmation) {
    var networkSwitch = networkFind(networkSelectedName);
    if (!networkSwitch) return;
    if (confirmation && !window.confirm(confirmation + " VDE switch \"" +
        networkSwitch.name + "\"?")) return;

    networkSetStatus((action === "start" ? "Starting " : "Stopping ") +
        networkSwitch.name + "...", false);
    networkRequest(action + "/vdeswitch", { name: networkSwitch.name }, function() {
        networkSetStatus("VDE switch " + (action === "start" ? "started." : "stopped."), false);
        networkLoad(true);
    });
}

function networkControlPlug(action, plugName) {
    var networkSwitch = networkFind(networkSelectedName);
    if (!networkSwitch) return;

    networkSetStatus((action === "start" ? "Starting " : "Stopping ") +
        plugName + "...", false);
    networkRequest(action + "/vdeplug",
        { name: networkSwitch.name, plug: plugName }, function() {
            networkSetStatus("VDE plug " + plugName + " " +
                (action === "start" ? "started." : "stopped."), false);
            networkLoad(true);
        });
}

function networkDeleteSwitch() {
    var networkSwitch = networkFind(networkSelectedName);
    if (!networkSwitch || !window.confirm("Delete VDE switch \"" +
        networkSwitch.name + "\"? Local links targeting it will also be removed.")) return;

    var switches = networkSwitches
        .filter(function(item) { return item.name !== networkSwitch.name; })
        .map(function(item) {
            var config = Object.assign({}, item.config);
            config.plugs = (config.plugs || []).filter(function(plug) {
                return plug.type !== "local_pair" ||
                    plug.peer_switch !== networkSwitch.name;
            });
            return config;
        });
    networkSetStatus("Deleting " + networkSwitch.name + "...", false);
    networkRequest("set/vdeswitch", { switches: switches }, function() {
        networkSelectedName = "";
        document.getElementById("network-detail").hidden = true;
        networkSetStatus("VDE switch deleted.", false);
        networkLoad(true);
    });
}

function networkRemoveDpipeDaemonFlag(argumentsText) {
    return argumentsText
        .replace(/(^|\s)(?:-d|"-d"|'(-d)')(?=\s|$)/g, "$1")
        .replace(/\s{2,}/g, " ")
        .trim();
}

function networkAddPlugRow(plug) {
    var row = document.createElement("div");
    row.className = "plug-editor-row";

    function addTextField(parent, labelText, value, className, multiline, inputType) {
        var label = document.createElement("label");
        label.textContent = labelText;
        var input = document.createElement(multiline ? "textarea" : "input");
        if (!multiline) input.type = inputType || "text";
        input.className = className;
        input.value = value == null ? "" : value;
        label.appendChild(input);
        parent.appendChild(label);
        return input;
    }

    addTextField(row, "Name", plug ? plug.name : "", "plug-name");

    var typeLabel = document.createElement("label");
    typeLabel.textContent = "Plug type";
    var typeSelect = document.createElement("select");
    typeSelect.className = "plug-type";
    [
        ["custom_dpipe", "Custom dpipe arguments"],
        ["local_pair", "Connect two local switches"],
        ["ssh_tunnel", "SSH tunnel"],
        ["vde_plug2tap", "VDE to TAP"]
    ].forEach(function(optionData) {
        var option = document.createElement("option");
        option.value = optionData[0];
        option.textContent = optionData[1];
        typeSelect.appendChild(option);
    });
    typeSelect.value = plug ? (plug.type || "custom_dpipe") : "local_pair";
    typeLabel.appendChild(typeSelect);
    row.appendChild(typeLabel);

    var options = document.createElement("div");
    options.className = "plug-editor-options";
    var initialArgs = plug && plug.args ? plug.args : "";
    if (plug && plug.cmd && plug.cmd.split("/").pop() === "dpipe") {
        initialArgs = networkRemoveDpipeDaemonFlag(initialArgs);
    }
    var values = {
        command: plug && plug.cmd ? plug.cmd : "dpipe",
        args: initialArgs,
        peerSwitch: plug && plug.peer_switch ? plug.peer_switch : "",
        sshHost: plug && plug.ssh_host ? plug.ssh_host : "",
        sshUser: plug && plug.ssh_user ? plug.ssh_user : "",
        sshPort: plug && plug.ssh_port ? plug.ssh_port : 22,
        remoteSocket: plug && plug.remote_socket ? plug.remote_socket : "",
        tapInterface: plug && plug.tap_interface ? plug.tap_interface : ""
    };
    var renderedType = typeSelect.value;

    function rememberOptions() {
        if (renderedType === "custom_dpipe") {
            var command = row.querySelector(".plug-command");
            var args = row.querySelector(".plug-arguments");
            if (command) values.command = command.value;
            if (args) values.args = args.value;
        } else if (renderedType === "local_pair") {
            var peer = row.querySelector(".plug-peer-switch");
            if (peer) values.peerSwitch = peer.value;
        } else if (renderedType === "ssh_tunnel") {
            var host = row.querySelector(".plug-ssh-host");
            var user = row.querySelector(".plug-ssh-user");
            var port = row.querySelector(".plug-ssh-port");
            var socket = row.querySelector(".plug-remote-socket");
            if (host) values.sshHost = host.value;
            if (user) values.sshUser = user.value;
            if (port) values.sshPort = port.value;
            if (socket) values.remoteSocket = socket.value;
        } else if (renderedType === "vde_plug2tap") {
            var tapInterface = row.querySelector(".plug-tap-interface");
            if (tapInterface) values.tapInterface = tapInterface.value;
        }
    }

    function showOptions() {
        rememberOptions();
        renderedType = typeSelect.value;
        options.replaceChildren();
        if (typeSelect.value === "custom_dpipe") {
            addTextField(options, "Executable", values.command, "plug-command");
            addTextField(options, "Arguments", values.args, "plug-arguments", true);
        } else if (typeSelect.value === "local_pair") {
            var owner = document.getElementById("network-original-name").value;
            var ownerText = document.createElement("p");
            ownerText.className = "plug-editor-help";
            ownerText.textContent = "Switch 1: " + owner +
                ". Start Switch 2 first, or enable both switches for application startup.";
            options.appendChild(ownerText);

            var peerLabel = document.createElement("label");
            peerLabel.textContent = "Switch 2";
            var peerSelect = document.createElement("select");
            peerSelect.className = "plug-peer-switch";
            var placeholder = document.createElement("option");
            placeholder.value = "";
            placeholder.textContent = "Select another configured switch";
            peerSelect.appendChild(placeholder);
            networkSwitches.forEach(function(networkSwitch) {
                if (networkSwitch.name === owner) return;
                var option = document.createElement("option");
                option.value = networkSwitch.name;
                option.textContent = networkSwitch.name +
                    (networkSwitch.running ? " (running)" : " (stopped)");
                peerSelect.appendChild(option);
            });
            peerSelect.value = values.peerSwitch;
            peerLabel.appendChild(peerSelect);
            options.appendChild(peerLabel);
        } else if (typeSelect.value === "ssh_tunnel") {
            addTextField(options, "Remote host", values.sshHost, "plug-ssh-host");
            addTextField(options, "SSH user", values.sshUser, "plug-ssh-user");
            addTextField(options, "SSH port", values.sshPort, "plug-ssh-port", false, "number")
                .min = "1";
            row.querySelector(".plug-ssh-port").max = "65535";
            addTextField(options, "Remote switch socket (optional)",
                values.remoteSocket, "plug-remote-socket");
            var keyHelp = document.createElement("p");
            keyHelp.className = "plug-editor-help";
            keyHelp.textContent =
                "Add the app's public key to the remote account and trust the server host key in Settings.";
            options.appendChild(keyHelp);
            var keyLink = document.createElement("a");
            keyLink.href = "settings.html";
            keyLink.textContent = "View SSH public key in Settings";
            options.appendChild(keyLink);
            var hostKeyLink = document.createElement("a");
            hostKeyLink.href = "settings.html#ssh-host-keys";
            hostKeyLink.textContent = "Add trusted server host key";
            options.appendChild(hostKeyLink);
        } else {
            var tapInput = addTextField(options, "TAP interface name",
                values.tapInterface, "plug-tap-interface");
            tapInput.maxLength = 15;
        }
    }

    var remove = document.createElement("button");
    remove.type = "button";
    remove.textContent = "Remove";
    remove.addEventListener("click", function() { row.remove(); });
    row.appendChild(remove);
    typeSelect.addEventListener("change", showOptions);
    row.appendChild(options);
    showOptions();
    document.getElementById("network-plug-editor").appendChild(row);
}

function networkShowEditor(networkSwitch) {
    var config = networkSwitch && networkSwitch.config ? networkSwitch.config : {};
    document.getElementById("network-original-name").value =
        networkSwitch ? networkSwitch.name : "";
    document.getElementById("network-name").value = config.name || "";
    document.getElementById("network-command").value = config.cmd || "";
    document.getElementById("network-arguments").value = config.args || "";
    document.getElementById("network-start-on-application-start").checked =
        !!config.start_on_application_start;
    var keepRunningInput = document.getElementById("network-keep-running-on-exit");
    keepRunningInput.checked = !!config.keep_running_on_exit;
    keepRunningInput.disabled = !!(networkSwitch &&
        (networkSwitch.running || (networkSwitch.plugs || []).some(function(plug) {
            return plug.running;
        })));
    document.getElementById("network-restart-on-failure").checked =
        !!config.restart_on_failure;

    var plugEditor = document.getElementById("network-plug-editor");
    plugEditor.replaceChildren();
    (config.plugs || []).forEach(networkAddPlugRow);
    document.getElementById("network-editor").hidden = false;
    document.getElementById("network-name").focus();
}

function networkCreateSwitch() {
    var addButton = document.getElementById("network-add");
    addButton.disabled = true;
    networkSetStatus("Loading switch configuration...", false);

    networkRequest("get/vdeswitch", {}, function(response) {
        var switches = Array.isArray(response.switches) ? response.switches : [];
        networkSwitches = switches;
        var highestNumber = 0;
        switches.forEach(function(networkSwitch) {
            var match = /^vdeswitch([0-9]+)$/.exec(networkSwitch.name);
            if (match) highestNumber = Math.max(highestNumber, Number(match[1]));
        });

        var name = "vdeswitch" + (highestNumber + 1);
        var config = {
            name: name,
            cmd: "/usr/bin/vde_switch",
            args: "-sock %VDESWITCH_DIR% -M %VDESWITCH_DIR%/mgmt",
            start_on_application_start: 0,
            plugs: []
        };
        var configurations = switches.map(function(item) { return item.config; });
        configurations.push(config);

        networkSetStatus("Creating " + name + "...", false);
        networkRequest("set/vdeswitch", { switches: configurations }, function() {
            networkRequest("get/vdeswitch", {}, function(readback) {
                networkSwitches = Array.isArray(readback.switches) ? readback.switches : [];
                networkRenderList();
                var created = networkFind(name);
                if (!created) {
                    networkSetStatus("The created switch was not returned by the application.", true);
                    addButton.disabled = false;
                    return;
                }

                networkSelectedName = name;
                networkRenderList();
                networkShowDetails(created);
                networkShowEditor(created);
                networkSetStatus("Created " + name + " and loaded its configuration.", false);
                addButton.disabled = false;
            }, function() {
                addButton.disabled = false;
            });
        }, function() {
            addButton.disabled = false;
        });
    }, function() {
        addButton.disabled = false;
    });
}

function networkHideEditor() {
    document.getElementById("network-editor").hidden = true;
}

function networkSave(event) {
    event.preventDefault();
    var originalName = document.getElementById("network-original-name").value;
    var name = document.getElementById("network-name").value.trim();
    var command = document.getElementById("network-command").value.trim();
    if (!name || !command) return;

    var plugs = [];
    var rows = document.querySelectorAll("#network-plug-editor .plug-editor-row");
    for (var index = 0; index < rows.length; ++index) {
        var row = rows[index];
        var type = row.querySelector(".plug-type").value;
        var plug = {
            name: row.querySelector(".plug-name").value.trim(),
            type: type,
            cmd: "dpipe",
            args: ""
        };
        if (!plug.name) {
            networkSetStatus("Every plug needs a name.", true);
            return;
        }
        if (type === "custom_dpipe") {
            plug.cmd = row.querySelector(".plug-command").value.trim();
            plug.args = row.querySelector(".plug-arguments").value;
            if (!plug.cmd) {
                networkSetStatus("Enter an executable for the custom dpipe plug.", true);
                return;
            }
        } else if (type === "local_pair") {
            plug.peer_switch = row.querySelector(".plug-peer-switch").value;
            if (!plug.peer_switch) {
                networkSetStatus("Select another configured switch for the local link.", true);
                return;
            }
        } else if (type === "ssh_tunnel") {
            plug.ssh_host = row.querySelector(".plug-ssh-host").value.trim();
            plug.ssh_user = row.querySelector(".plug-ssh-user").value.trim();
            plug.ssh_port = Number(row.querySelector(".plug-ssh-port").value);
            plug.remote_socket = row.querySelector(".plug-remote-socket").value.trim();
            if (!plug.ssh_host || !plug.ssh_user ||
                !Number.isInteger(plug.ssh_port) ||
                plug.ssh_port < 1 || plug.ssh_port > 65535) {
                networkSetStatus("Enter a valid SSH host, user, and port.", true);
                return;
            }
        } else if (type === "vde_plug2tap") {
            plug.tap_interface = row.querySelector(".plug-tap-interface").value.trim();
            if (!/^[A-Za-z0-9_.-]{1,15}$/.test(plug.tap_interface) ||
                plug.tap_interface === "." || plug.tap_interface === ".." ||
                plug.tap_interface.charAt(0) === "-") {
                networkSetStatus("Enter a valid TAP interface name (up to 15 characters).", true);
                return;
            }
        }
        plugs.push(plug);
    }

    var existing = originalName ? networkFind(originalName) : null;
    var updated = Object.assign({}, existing && existing.config ? existing.config : {}, {
        name: name,
        cmd: command,
        args: document.getElementById("network-arguments").value,
        start_on_application_start:
            document.getElementById("network-start-on-application-start").checked ? 1 : 0,
        keep_running_on_exit:
            document.getElementById("network-keep-running-on-exit").checked ? 1 : 0,
        restart_on_failure:
            document.getElementById("network-restart-on-failure").checked ? 1 : 0,
        plugs: plugs
    });
    var switches = networkSwitches.map(function(item) {
        if (item.name === originalName) return updated;
        if (!originalName || originalName === name) return item.config;
        var config = Object.assign({}, item.config);
        config.plugs = (config.plugs || []).map(function(plug) {
            if (plug.type !== "local_pair" || plug.peer_switch !== originalName) return plug;
            return Object.assign({}, plug, { peer_switch: name });
        });
        return config;
    });
    if (!originalName) switches.push(updated);

    networkSetStatus("Saving switch configuration...", false);
    networkRequest("set/vdeswitch", { switches: switches }, function() {
        networkSelectedName = name;
        networkHideEditor();
        networkLoad(true);
        networkSetStatus("Configuration saved. Running switches are not restarted automatically.", false);
    });
}

$(document).ready(function() {
    loadMenu();
    document.getElementById("network-reload").addEventListener("click", function() {
        networkLoad();
        networkLoadMachines();
    });
    document.getElementById("network-add").addEventListener("click", function() {
        networkCreateSwitch();
    });
    document.getElementById("network-edit").addEventListener("click", function() {
        var selected = networkFind(networkSelectedName);
        if (selected) networkShowEditor(selected);
    });
    document.getElementById("network-start").addEventListener("click", function() {
        networkControlSwitch("start", "");
    });
    document.getElementById("network-stop").addEventListener("click", function() {
        networkControlSwitch("stop", "Stop");
    });
    document.getElementById("network-delete").addEventListener("click", networkDeleteSwitch);
    document.getElementById("network-cancel").addEventListener("click", networkHideEditor);
    document.getElementById("network-add-plug").addEventListener("click", function() {
        networkAddPlugRow(null);
    });
    document.getElementById("network-form").addEventListener("submit", networkSave);
    networkLoad();
    networkLoadMachines();
    window.setInterval(networkLoad, 2000);
});
