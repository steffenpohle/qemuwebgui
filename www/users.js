function user_render_sessions(container, user) {
	container.innerHTML = "";
	var title = document.createElement("strong");
	title.textContent = "Authenticated browsers";
	container.appendChild(title);

	var removeAll = document.createElement("button");
	removeAll.type = "button";
	removeAll.textContent = "Remove all";
	removeAll.addEventListener("click", function() {
		if (window.confirm("Remove all authenticated browser sessions for " + user.username + "?"))
			user_remove_all_sessions(user.uid);
	});
	container.appendChild(document.createTextNode(" "));
	container.appendChild(removeAll);

	var sessions = Array.isArray(user.sessions) ? user.sessions : [];
	if (sessions.length === 0) {
		container.appendChild(document.createTextNode(" No authenticated browsers."));
		return;
	}

	var list = document.createElement("table");
	list.style.width = "100%";
	var header = list.insertRow();
	["Browser session", "IP address", "Last used", "Action"].forEach(function(label) {
		var th = document.createElement("th");
		th.textContent = label;
		header.appendChild(th);
	});

	sessions.forEach(function(session, index) {
		var sessionRow = list.insertRow();
		sessionRow.insertCell().textContent = "Browser " + (index + 1);
		sessionRow.insertCell().textContent = session.ip || "Not available";
		var lastUsed = Number(session.last_used);
		sessionRow.insertCell().textContent = lastUsed > 0
			? new Date(lastUsed * 1000).toLocaleString()
			: "Not available";

		var action = sessionRow.insertCell();
		var remove = document.createElement("button");
		remove.type = "button";
		remove.textContent = "Remove";
		remove.addEventListener("click", function() {
			user_remove_session(user.uid, session.id);
		});
		action.appendChild(remove);
	});
	container.appendChild(list);
}

function user_load_sessions(uid) {
	$.ajax({
		type: "POST",
		url: "get/user",
		data: JSON.stringify({ uid: uid }),
		success: function(response) {
			var user;
			try {
				user = JSON.parse(response);
			} catch (error) {
				alert("Could not load authenticated browser sessions.");
				return;
			}
			var detailUid = document.getElementById("user_uid");
			var container = document.getElementById("user_sessions");
			if (!detailUid || !container || detailUid.value != uid)
				return;
			if (user.result === "error") {
				alert("Could not load authenticated browser sessions.");
				return;
			}
			user_render_sessions(container, user);
		},
		error: function() {
			alert("Could not contact the server to load authenticated browser sessions.");
		}
	});
}

function user_remove_session(uid, sessionId) {
	user_session_request("del/session", { uid: uid, session_id: sessionId });
}

function user_remove_all_sessions(uid) {
	user_session_request("del/sessions", { uid: uid });
}

function user_session_request(url, data) {
	$.ajax({
		type: "POST",
		url: url,
		data: JSON.stringify(data),
		success: function(response) {
			var result;
			try {
				result = JSON.parse(response);
			} catch (error) {
				alert("Could not update authenticated browser sessions.");
				return;
			}
			if (result.result !== "success") {
				alert("Could not update authenticated browser sessions.");
				return;
			}
			user_load_sessions(data.uid);
		},
		error: function() {
			alert("Could not contact the server to update authenticated browser sessions.");
		}
	});
}
