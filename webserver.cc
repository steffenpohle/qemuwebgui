
#include <unistd.h>
#include <chrono>
#include <UDPTCPNetwork.h>

#include <sys/stat.h>

#include "qemuwebgui.h"
#include "webserver.h"
#include "inmemorytar.h"


InMemoryTar assets;

int isfile(std::string fname) {
    struct stat st;

    if (stat (fname.c_str(), &st) == -1) return 0;
    if ((st.st_mode & S_IFMT) == S_IFREG) return 1;

    return 0;
};

void *webserver_thread(void *ignored_argument) {
    MyWebServer webserver;

    debug ("");

    webserver.SetupPorts(config.GetHttpPort(), config.GetHttpsPort());
    webserver.SetupSSL(config.GetHttpsKey(), config.GetHttpsCrt());
    debugerror ("Webserver running at http://localhost:%d and https://localhost:%d",
            config.GetHttpPort(), config.GetHttpsPort());
    webserver.LoadUsers();
    webserver.Start();
    std::chrono::steady_clock::time_point last_user_save = std::chrono::steady_clock::now();
    std::chrono::steady_clock::time_point last_process_monitor =
        std::chrono::steady_clock::now();

    while (isrunning) {
        webserver.Loop();
        std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now();
        if (now - last_process_monitor >= std::chrono::seconds(1)) {
            MonitorQEMUs();
            MonitorVDESwitches();
            last_process_monitor = now;
        }
        if (now - last_user_save >= std::chrono::hours(1)) {
            webserver.SaveLastUsed();
            last_user_save = now;
        }
        usleep (200);
    }

    isrunning = 0;    // force running to 0
    webserver.Stop();
    webserver.SaveLastUsed();

    return NULL;
};


/// @brief Callback function for each webrequest. If the corret cookie is set
/// @brief We check it with the users and if not correct respond with the logon page.
/// @param requestbuffer requested headers from the webbrowser
/// @param webclient webclient to respond to
/// @return 1 on success, 0 on error
int MyWebServer::HandleRequest (WebRequestBuffer *requestbuffer, WebServerClient *webclient) {
    InMemoryFile *imf_do_not_free = NULL;
    std::string request;
    JSONParse jp;
    std::string authheader;
    std::string cookie,c1;
    std::string cmd;
    std::string obj;
    uint64_t uid;
    char *buffer = NULL;
    int buffersize = 0;
    int bufferlen = 0;

    if (requestbuffer == NULL || webclient == NULL) return 0;
    request = requestbuffer->GetRequest();
    const std::string::size_type queryStart = request.find('?');
    if (queryStart != std::string::npos) request.erase(queryStart);
    requestbuffer->GetRequestCmdObj(&cmd, &obj, &jp);
    bufferlen = requestbuffer->GetBuffer(&buffer, &buffersize);
    buffer[bufferlen] = 0;
    // debug ("'%s'", buffer);

    //
    // check for valid cookie
    cookie = requestbuffer->GetCookie((std::string)"UserManagement_sessionToken");
    uid = users.CheckSSIDAndGetUID(cookie);
    //
    // still no user, check for auth string
    if (uid == 0) {
        std::string authheader = requestbuffer->GetHeader("Authorization");
        uid = users.CheckAuthorization(authheader);
    }

    if (config.GetDebug()) {
        debug ("request:%s cmd:%s obj:%s uid:%lld", request.c_str(), cmd.c_str(), obj.c_str(), uid);
    }

    if (request.compare("/setup") == 0) {
        API_Setup(requestbuffer, webclient, &jp);
        requestbuffer->Clear();
        return 1;
    }

    //
    // if there is a login or a logout request. Handle the login. If correct redirect to index.html
    if (request.compare("/login") == 0) {
        ProcessLogin(requestbuffer, webclient, &jp);
        requestbuffer->Clear();
        return 1;
    }

    if (request.compare("/logoff") == 0 || request.compare("/logout") == 0 ) {
        ProcessLogout(requestbuffer, webclient, &jp);
        requestbuffer->Clear();
        return 1;
    }

    //
    // if the request does not contain a valid cookie, redirect to the lgoin page. 
    // also check for the default page.
    if (users.NeedsSetup() &&
            request.find(".js") != request.length()-3 &&
            request.find(".css") != request.length()-4 &&
            request.compare ("/favicon.png") != 0) {
            debug ("change: %s -> /setup.html", request.c_str());
            request = "/setup.html";
    }
    else if (request.find(".js") != request.length()-3 &&
            request.find(".css") != request.length()-4 &&
            request.compare ("/favicon.png") != 0 && uid == 0) {
            debug ("change: %s -> /login.html", request.c_str());
            request = "/login.html";
    }
    if (request.compare ("/") == 0) request = "/index.html";

    //
    // hanlde the request
    if (request.compare("/get/users") == 0) {
        API_GetUsers(requestbuffer, webclient, &jp);
    }

    else if (request.compare("/get/user") == 0) {
        API_GetUser(requestbuffer, webclient, &jp);
    }

    else if (request.compare("/add/user") == 0) {
        API_AddUser(requestbuffer, webclient, &jp);
    }

    else if (request.compare("/del/user") == 0) {
        API_DelUser(requestbuffer, webclient, &jp);
    }

    else if (request.compare("/del/session") == 0) {
        API_DelSession(requestbuffer, webclient, &jp);
    }

    else if (request.compare("/del/sessions") == 0) {
        API_DelSessions(requestbuffer, webclient, &jp);
    }

    else if (request.compare("/set/user") == 0) {
        API_SetUser(requestbuffer, webclient, &jp);
    }

    else if (request.compare("/set/password") == 0) {
        API_SetPassword(requestbuffer, webclient, &jp);
    }

    else if (request.compare("/get/settings") == 0) {
        API_GetSettings(requestbuffer, webclient, &jp);
    }

    else if (request.compare("/set/debug") == 0) {
        API_SetDebug(requestbuffer, webclient, &jp);
    }

    else if (request.compare("/get/vdeswitch") == 0) {
        API_GetVDESwitches(requestbuffer, webclient);
    }

    else if (request.compare("/set/vdeswitch") == 0) {
        API_SetVDESwitches(requestbuffer, webclient, &jp);
    }

    else if (request.compare("/start/vdeswitch") == 0) {
        API_ControlVDESwitch(requestbuffer, webclient, &jp, true);
    }

    else if (request.compare("/stop/vdeswitch") == 0) {
        API_ControlVDESwitch(requestbuffer, webclient, &jp, false);
    }

    else if (request.compare("/start/vdeplug") == 0) {
        API_ControlVDESwitchPlug(requestbuffer, webclient, &jp, true);
    }

    else if (request.compare("/stop/vdeplug") == 0) {
        API_ControlVDESwitchPlug(requestbuffer, webclient, &jp, false);
    }

    else if (request.compare("/get/qemu") == 0) {
        API_GetQEMUs(requestbuffer, webclient);
    }

    else if (request.compare("/get/qemu/architectures") == 0) {
        API_GetQEMUArchitectures(requestbuffer, webclient);
    }

    else if (request.compare("/get/qemu/machines") == 0) {
        API_GetQEMUMachines(requestbuffer, webclient, &jp);
    }

    else if (request.compare("/get/qemu/images") == 0) {
        API_GetQEMUImages(requestbuffer, webclient);
    }

    else if (request.compare("/create/qemu/disk") == 0) {
        API_CreateQEMUDisk(requestbuffer, webclient, &jp);
    }

    else if (request.compare("/get/disks") == 0) {
        API_GetDisks(requestbuffer, webclient);
    }

    else if (request.compare("/delete/disk") == 0) {
        API_DeleteDisk(requestbuffer, webclient, &jp);
    }

    else if (request.compare("/copy/disk") == 0) {
        API_CopyDisk(requestbuffer, webclient, &jp);
    }

    else if (request.compare("/rename/disk") == 0) {
        API_RenameDisk(requestbuffer, webclient, &jp);
    }

    else if (request.compare("/resize/disk") == 0) {
        API_ResizeDisk(requestbuffer, webclient, &jp);
    }

    else if (request.compare("/get/isos") == 0) {
        API_GetISOs(requestbuffer, webclient);
    }

    else if (request.compare("/set/qemu") == 0) {
        API_SetQEMUs(requestbuffer, webclient, &jp);
    }

    else if (request.compare("/start/qemu") == 0) {
        API_ControlQEMU(requestbuffer, webclient, &jp, true);
    }

    else if (request.compare("/stop/qemu") == 0) {
        API_ControlQEMU(requestbuffer, webclient, &jp, false);
    }

    else if (request.compare("/vnc/connect") == 0) {
        API_VNCConnect(requestbuffer, webclient, &jp);
    }

    else if (request.compare("/vnc/frame") == 0) {
        API_VNCFrame(requestbuffer, webclient, &jp);
    }

    else if (request.compare("/vnc/input") == 0) {
        API_VNCInput(requestbuffer, webclient, &jp);
    }

    else if (request.compare("/vnc/disconnect") == 0) {
        API_VNCDisconnect(requestbuffer, webclient, &jp);
    }

    else if (request.compare("/get/sshkey") == 0) {
        API_GetSSHKey(requestbuffer, webclient);
    }

    else if (request.compare("/create/sshkey") == 0) {
        API_CreateSSHKey(requestbuffer, webclient);
    }

    else if (request.compare("/get/sshhostkey") == 0) {
        API_FetchSSHHostKey(requestbuffer, webclient, &jp);
    }

    else if (request.compare("/add/sshhostkey") == 0) {
        API_AddSSHHostKey(requestbuffer, webclient, &jp);
    }

    //
    // default behaviour, if none of the above requests match
    else if (isfile("www"+request)) {
        if (webclient->SendResponseFile(requestbuffer, request, "") != 1) return 0;
    }
    else if (assets.FindFile("www"+request, &imf_do_not_free)) {
        if (imf_do_not_free == NULL) return 0;
        if (webclient->SendResponseFileFromMemory(requestbuffer, request, "", 
                                            (void*) imf_do_not_free->mem, 
                                            imf_do_not_free->memsize) != 1) return 0;
    }
    else {
        if (config.GetDebug()) debug (" error: %s", request.c_str());
        return 0;
    }

    requestbuffer->Clear();
    return 1;
};



int MyWebServer::API_GetUsers(WebRequestBuffer *rqbuffer, WebServerClient *webclient, JSONParse *jp) {
    JSONParse jpresponse;
    int s = 0, n = 0;

    jp->GetValueInt("start", &s);
    jp->GetValueInt("number", &n);
    users.GetUsers(&jpresponse, s, n);

    if (webclient->SendResponseData(rqbuffer, jpresponse.ToString(), "") != 1) return 0;

    return 1;
};

int MyWebServer::API_GetUser(WebRequestBuffer *rqbuffer, WebServerClient *webclient, JSONParse *jp) {
    JSONParse jpresponse;
    int64_t uid = 0;

    jp->GetValueInt64("uid", &uid);
    if (uid == 0 || !users.GetUser(uid, &jpresponse))
        jpresponse.AddObject("result", "error");

    if (webclient->SendResponseData(rqbuffer, jpresponse.ToString(), "") != 1) return 0;
    return 1;
};


int MyWebServer::API_AddUser(WebRequestBuffer *rqbuffer, WebServerClient *webclient, JSONParse *jp) {
    JSONParse jpresponse;
    std::string name;
    std::string password;
    std::string email;

    jp->GetValueString("name", &name);
    jp->GetValueString("password", &password);
    jp->GetValueString("email", &email);

    if (users.NewUser(name, password, email)) jpresponse.AddObject("result", "success");
    else                               jpresponse.AddObject("result", "error");

    if (webclient->SendResponseData(rqbuffer, jpresponse.ToString(), "") != 1) return 0;

    return 1;
};


int MyWebServer::API_SetUser(WebRequestBuffer *rqbuffer, WebServerClient *webclient, JSONParse *jp) {
    JSONParse jpresponse;
    int64_t uid = 0;
    std::string name;
    std::string email;
    std::string password;

    jp->GetValueInt64("uid", &uid);
    jp->GetValueString("email", &email);
    jp->GetValueString("name", &name);
    jp->GetValueString("password", &password);

    if (password.length() > 0) {
        if (password.length() > 4 && users.SetPassword(uid, password))
            jpresponse.AddObject("result", "success");
        else
            jpresponse.AddObject("result", "error");
    }
    else {
        if (users.SetUser(uid, name, email)) jpresponse.AddObject("result", "success");
        else                                 jpresponse.AddObject("result", "error");
    }

    if (webclient->SendResponseData(rqbuffer, jpresponse.ToString(), "") != 1) return 0;

    return 1;
};


int MyWebServer::API_SetPassword(WebRequestBuffer *rqbuffer, WebServerClient *webclient, JSONParse *jp) {
    JSONParse jpresponse;
    int64_t uid = 0;
    std::string password;

    jp->GetValueInt64("uid", &uid);
    jp->GetValueString("password", &password);

    if (uid != 0 && password.length() > 4 && users.SetPassword(uid, password))
        jpresponse.AddObject("result", "success");
    else
        jpresponse.AddObject("result", "error");

    if (webclient->SendResponseData(rqbuffer, jpresponse.ToString(), "") != 1) return 0;

    return 1;
};

int MyWebServer::API_Setup(WebRequestBuffer *rqbuffer, WebServerClient *webclient, JSONParse *jp) {
    JSONParse jpresponse;
    std::string password;

    jp->GetValueString("password", &password);
    if (users.SetupInitialUser(password))
        jpresponse.AddObject("result", "success");
    else
        jpresponse.AddObject("result", "error");

    if (webclient->SendResponseData(rqbuffer, jpresponse.ToString(), "") != 1) return 0;
    return 1;
};


int MyWebServer::API_GetSettings(WebRequestBuffer *rqbuffer, WebServerClient *webclient, JSONParse *jp) {
    JSONParse jpresponse;

    jpresponse = config.GetJSON();
    if (webclient->SendResponseData(rqbuffer, jpresponse.ToString(), "") != 1) return 0;

    return 1;
};

int MyWebServer::API_SetDebug(WebRequestBuffer *rqbuffer,
                              WebServerClient *webclient, JSONParse *jp) {
    JSONParse response;
    int enabled = -1;
    const bool validRequest = jp != nullptr &&
        jp->GetValueInt("enabled", &enabled) &&
        (enabled == 0 || enabled == 1);
    if (validRequest) {
        config.SetDebug(enabled);
        response.AddObject("result", "success");
        response.AddObject("enabled", enabled);
    } else {
        response.AddObject("result", "error");
        response.AddObject("message", "The enabled value must be 0 or 1.");
    }

    if (webclient->SendResponseData(rqbuffer, response.ToString(), "") != 1) return 0;
    return 1;
};

int MyWebServer::API_DelUser(WebRequestBuffer *rqbuffer, WebServerClient *webclient, JSONParse *jp) {
    JSONParse jpresponse;
    int64_t uid = 0;

    jp->GetValueInt64("uid", &uid);

    debug ("uid: %ld    jp:%s\n", uid, jp->ToString().c_str());

    if (users.DeleteUser(uid)) jpresponse.AddObject("result", "success");
    else                       jpresponse.AddObject("result", "error");

    if (webclient->SendResponseData(rqbuffer, jpresponse.ToString(), "") != 1) return 0;

    return 1;
};

int MyWebServer::API_DelSession(WebRequestBuffer *rqbuffer, WebServerClient *webclient, JSONParse *jp) {
    JSONParse jpresponse;
    int64_t uid = 0;
    std::string session_id;
    jp->GetValueInt64("uid", &uid);
    jp->GetValueString("session_id", &session_id);

    if (uid != 0 && !session_id.empty() && users.RemoveSession(uid, session_id))
        jpresponse.AddObject("result", "success");
    else
        jpresponse.AddObject("result", "error");

    if (webclient->SendResponseData(rqbuffer, jpresponse.ToString(), "") != 1) return 0;
    return 1;
};

int MyWebServer::API_DelSessions(WebRequestBuffer *rqbuffer, WebServerClient *webclient, JSONParse *jp) {
    JSONParse jpresponse;
    int64_t uid = 0;
    jp->GetValueInt64("uid", &uid);

    if (uid != 0 && users.ResetSessionId(uid))
        jpresponse.AddObject("result", "success");
    else
        jpresponse.AddObject("result", "error");

    if (webclient->SendResponseData(rqbuffer, jpresponse.ToString(), "") != 1) return 0;
    return 1;
};


int MyWebServer::ProcessLogin (WebRequestBuffer *rqbuffer, WebServerClient *webclient, JSONParse *jp) {
    JSONParse jpresponse;
    jpresponse.Clear();
    std::string username = "";
    std::string password = "";
    std::string ssid = "";
    std::string header = "";
    std::string expires = "";
    char txt[255] = "";
    int maxage = 24*3600 * DEFAULT_COOKIE_EXPIREDAYS;
    uint64_t uid;

    debug ("************************** %s\n", jp->ToString().c_str());
    jp->GetValueString("login_user", &username);
    jp->GetValueString("login_password", &password);

    uid = users.Login(username, password, &ssid, webclient->GetRemoteAddr());
    if (uid == 0) {
        debug ("login failed for user: %s\n", username.c_str());
        jpresponse.AddObject("login", "failed");
        snprintf (txt, 255, "Set-Cookie: UserManagement_sessionToken=0; max-age=0; path=/;\r\n");
        header = txt;
    }
    else {
        debug ("login accepted user: %s\n", username.c_str());
        jpresponse.AddObject("login", "ok");
        snprintf (txt, 255, "Set-Cookie: UserManagement_sessionToken=%lu %s; max-age=%d; path=/;\r\n", uid, ssid.c_str(), maxage);
        header = txt;
    }   

    if (webclient->SendResponseData(rqbuffer, jpresponse.ToString(), header) != 1) return 0;

    return 1;
}


int MyWebServer::ProcessLogout (WebRequestBuffer *rqbuffer, WebServerClient *webclient, JSONParse *jp) {
    JSONParse jpresponse;
    jpresponse.Clear();
    std::string username = "";
    std::string password = "";
    std::string ssid = "";
    std::string header = "";
    std::string expires = "";
    char txt[255] = "";

    debug ("logout\n");
    jpresponse.AddObject("login", "failed");
    snprintf (txt, 255, "Set-Cookie: UserManagement_sessionToken=0; max-age=0; path=/;\r\n");
    header = txt;
    if (webclient->SendResponseData(rqbuffer, jpresponse.ToString(), header) != 1) return 0;

    return 1;
}
