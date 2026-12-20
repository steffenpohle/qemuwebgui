

function redirect(destination) {
	window.location.replace(destination);
}


function loadMenu() {
    let debug = document.getElementById("debug");

    $.ajax({
        type: "POST",
        url: 'menu.html',
        data: "",
        success: function(response) {
            let menu = document.getElementById("menu");
            menu.innerHTML = response;
       },
       error: function(error) {
           if (debug) debug.textContent = "Could not load menu.";
       }
   });
}

