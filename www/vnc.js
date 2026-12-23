var vncSessionId = "";
var vncStopped = false;
var vncConnecting = false;
var vncGeneration = 0;
var vncMachineName = "";
var vncButtons = 0;
var vncLastPointerTime = 0;
var vncLastPointerButtons = -1;
var vncPressedKeys = Object.create(null);

function vncSetStatus(message, isError) {
    var status = document.getElementById("vnc-status");
    status.textContent = message;
    status.className = "status-text" + (isError ? " status-error" : "");
}

function vncUpdateControls() {
    document.getElementById("vnc-connect").disabled =
        !vncMachineName || vncConnecting;
    document.getElementById("vnc-connect").textContent =
        vncSessionId ? "Reconnect" : "Connect";
    document.getElementById("vnc-disconnect").disabled = !vncSessionId;
}

function vncRequest(url, data) {
    return fetch(url, {
        method: "POST",
        credentials: "same-origin",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify(data)
    }).then(function(response) {
        return response.json();
    });
}

function vncSendInput(data) {
    if (!vncSessionId || vncStopped) return;
    data.session = vncSessionId;
    vncRequest("/vnc/input", data).then(function(response) {
        if (!response || response.result !== "success") {
            vncSetStatus(response && response.message
                ? response.message : "Could not send input to the VNC server.", true);
        }
    }).catch(function() {
        vncSetStatus("Could not contact the VNC server.", true);
    });
}

function vncPointerPosition(event) {
    var canvas = document.getElementById("vnc-canvas");
    var bounds = canvas.getBoundingClientRect();
    if (!bounds.width || !bounds.height || !canvas.width || !canvas.height) {
        return null;
    }
    return {
        x: Math.max(0, Math.min(canvas.width - 1,
            Math.floor((event.clientX - bounds.left) * canvas.width / bounds.width))),
        y: Math.max(0, Math.min(canvas.height - 1,
            Math.floor((event.clientY - bounds.top) * canvas.height / bounds.height)))
    };
}

function vncSendPointer(event, force) {
    var position = vncPointerPosition(event);
    if (!position) return;
    var now = Date.now();
    if (!force && now - vncLastPointerTime < 30 &&
        vncButtons === vncLastPointerButtons) return;
    vncLastPointerTime = now;
    vncLastPointerButtons = vncButtons;
    vncSendInput({
        type: "pointer",
        x: position.x,
        y: position.y,
        buttonMask: vncButtons
    });
}

function vncKeySym(event) {
    var specialKeys = {
        Backspace: 0xff08, Tab: 0xff09, Enter: 0xff0d, Escape: 0xff1b,
        Delete: 0xffff, Insert: 0xff63, Home: 0xff50, End: 0xff57,
        PageUp: 0xff55, PageDown: 0xff56,
        ArrowLeft: 0xff51, ArrowUp: 0xff52, ArrowRight: 0xff53,
        ArrowDown: 0xff54, Shift: 0xffe1, Control: 0xffe3,
        Alt: 0xffe9, Meta: 0xffe7, CapsLock: 0xffe5, NumLock: 0xff7f,
        " ": 0x20
    };
    if (specialKeys[event.key]) return specialKeys[event.key];
    var functionKey = /^F([1-9]|1[0-2])$/.exec(event.key);
    if (functionKey) return 0xffbd + Number(functionKey[1]);
    if (event.key.length === 1) {
        var codePoint = event.key.codePointAt(0);
        return codePoint < 0x100 ? codePoint : 0x01000000 | codePoint;
    }
    return 0;
}

function vncReleaseKeys() {
    Object.keys(vncPressedKeys).forEach(function(key) {
        vncSendInput({ type: "key", key: Number(key), down: 0 });
        delete vncPressedKeys[key];
    });
}

function vncDisconnect() {
    if (!vncSessionId) return;
    vncStopped = true;
    ++vncGeneration;
    var session = vncSessionId;
    vncSessionId = "";
    vncUpdateControls();
    vncRequest("/vnc/disconnect", { session: session }).catch(function() {
        vncSetStatus("Could not contact the server to disconnect.", true);
    });
    vncSetStatus("Disconnected.", false);
}

function vncPollFrame(generation) {
    if (generation !== vncGeneration || vncStopped || !vncSessionId) return;
    vncRequest("/vnc/frame", { session: vncSessionId }).then(function(response) {
        if (generation !== vncGeneration || vncStopped) return;
        if (!response || response.result !== "success" || !response.image) {
            vncSetStatus(response && response.message
                ? response.message : "Could not read the VNC framebuffer.", true);
            vncStopped = true;
            vncUpdateControls();
            return;
        }

        var canvas = document.getElementById("vnc-canvas");
        if (canvas.width !== response.width || canvas.height !== response.height) {
            canvas.width = response.width;
            canvas.height = response.height;
        }
        var binary = atob(response.image);
        var pixels = new Uint8Array(binary.length);
        for (var index = 0; index < binary.length; ++index) {
            pixels[index] = binary.charCodeAt(index);
        }
        var image = new Image();
        var imageUrl = URL.createObjectURL(
            new Blob([pixels], { type: "image/png" }));
        image.onload = function() {
            URL.revokeObjectURL(imageUrl);
            if (generation !== vncGeneration || vncStopped) return;
            canvas.getContext("2d").drawImage(image, 0, 0);
            vncSetStatus("Connected to " +
                document.getElementById("vnc-heading").textContent + ".", false);
            window.setTimeout(function() {
                vncPollFrame(generation);
            }, 250);
        };
        image.onerror = function() {
            URL.revokeObjectURL(imageUrl);
            if (generation !== vncGeneration || vncStopped) return;
            vncSetStatus("Could not decode the VNC framebuffer image.", true);
            window.setTimeout(function() {
                vncPollFrame(generation);
            }, 1000);
        };
        image.src = imageUrl;
    }).catch(function() {
        if (generation !== vncGeneration || vncStopped) return;
        vncSetStatus("Could not contact the VNC server.", true);
        vncStopped = true;
        vncUpdateControls();
    });
}

function vncConnect() {
    if (!vncMachineName || vncConnecting) return;

    var oldSession = vncSessionId;
    var generation = ++vncGeneration;
    vncSessionId = "";
    vncStopped = true;
    vncConnecting = true;
    vncButtons = 0;
    vncPressedKeys = Object.create(null);
    vncUpdateControls();
    vncSetStatus("Connecting to the virtual machine...", false);

    var cleanup = oldSession
        ? vncRequest("/vnc/disconnect", { session: oldSession })
        : Promise.resolve();
    cleanup.catch(function() {
        vncSetStatus("Could not close the previous VNC session; retrying.", true);
    }).then(function() {
        if (generation !== vncGeneration) return null;
        return vncRequest("/vnc/connect", { name: vncMachineName });
    }).then(function(response) {
        if (generation !== vncGeneration || !response) return;
        if (response.result !== "success" || !response.session) {
            vncSetStatus(response.message || "Could not connect to the VNC server.", true);
            return;
        }
        vncSessionId = response.session;
        vncStopped = false;
        document.getElementById("vnc-heading").textContent =
            "VNC viewer: " + response.name;
        var canvas = document.getElementById("vnc-canvas");
        canvas.getContext("2d").clearRect(0, 0, canvas.width, canvas.height);
        vncPollFrame(generation);
    }).catch(function() {
        if (generation === vncGeneration) {
            vncSetStatus("Could not contact the server.", true);
        }
    }).then(function() {
        if (generation !== vncGeneration) return;
        vncConnecting = false;
        vncUpdateControls();
    });
}

$(document).ready(function() {
    vncMachineName = new URLSearchParams(window.location.search).get("name") || "";
    if (!vncMachineName) {
        vncStopped = true;
        vncSetStatus("No virtual machine was selected.", true);
        vncUpdateControls();
        return;
    }

    document.getElementById("vnc-connect").addEventListener("click", vncConnect);
    document.getElementById("vnc-disconnect").addEventListener("click",
        vncDisconnect);
    var canvas = document.getElementById("vnc-canvas");
    canvas.addEventListener("pointerdown", function(event) {
        canvas.focus();
        if (event.button === 0) vncButtons |= 1;
        else if (event.button === 1) vncButtons |= 2;
        else if (event.button === 2) vncButtons |= 4;
        if (canvas.setPointerCapture) canvas.setPointerCapture(event.pointerId);
        vncSendPointer(event, true);
        event.preventDefault();
    });
    canvas.addEventListener("pointermove", function(event) {
        vncSendPointer(event, false);
    });
    canvas.addEventListener("pointerup", function(event) {
        if (event.button === 0) vncButtons &= ~1;
        else if (event.button === 1) vncButtons &= ~2;
        else if (event.button === 2) vncButtons &= ~4;
        vncSendPointer(event, true);
        event.preventDefault();
    });
    canvas.addEventListener("pointercancel", function(event) {
        vncButtons = 0;
        vncSendPointer(event, true);
    });
    canvas.addEventListener("contextmenu", function(event) {
        event.preventDefault();
    });
    canvas.addEventListener("keydown", function(event) {
        var key = vncKeySym(event);
        if (key) {
            vncSendInput({ type: "key", key: key, down: 1 });
            vncPressedKeys[key] = true;
            event.preventDefault();
        }
    });
    canvas.addEventListener("keyup", function(event) {
        var key = vncKeySym(event);
        if (key) {
            vncSendInput({ type: "key", key: key, down: 0 });
            delete vncPressedKeys[key];
            event.preventDefault();
        }
    });
    canvas.addEventListener("blur", function() {
        vncReleaseKeys();
        if (vncButtons !== 0) {
            vncButtons = 0;
            vncSendPointer({
                clientX: canvas.getBoundingClientRect().left,
                clientY: canvas.getBoundingClientRect().top
            }, true);
        }
    });
    window.addEventListener("blur", vncReleaseKeys);

    vncUpdateControls();
    vncConnect();

    window.addEventListener("pagehide", function() {
        if (!vncSessionId) return;
        navigator.sendBeacon("/vnc/disconnect",
            new Blob([JSON.stringify({ session: vncSessionId })],
                { type: "application/json" }));
    });
});