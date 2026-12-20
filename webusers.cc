/*
 * login.html will authenticate the user and set a cookie in the webbrwoser with
 * the uid and the session id. If these are not anymore valid a login page should 
 * be displayed.
 */


#include <stdint.h>
#include <string>

#include "qemuwebgui.h"
#include "webusers.h"
#include "webserver.h"



/***************************************************************************************
 * WebUser
 * - will handle user authentication
 */

WebUser::WebUser() {   
    user_id = -1;
};


WebUser::~WebUser() {

};


bool WebUser::isSSIDValid (std::string ssidhash) {
    std::list<WebUserSession>::iterator si;
    int64_t now = (int64_t)time(NULL);
    for (si = sessions.begin(); si != sessions.end(); ++si) {
        if (si->ssid_hash.compare(ssidhash) == 0) {
            if (si->last_used != now) {
                si->last_used = now;
            }
            return true;
        }
    }
    return false;
};

bool WebUser::SaveLastUsed() {
    bool changed = false;
    std::list<WebUserSession>::iterator si;
    for (si = sessions.begin(); si != sessions.end(); ++si) {
        if (si->saved_last_used != si->last_used) {
            si->saved_last_used = si->last_used;
            changed = true;
        }
    }
    return changed;
}


uint64_t WebUser::Login (std::string name, std::string password) {
    std::string passhash;
    password = password + user_salt;
    passhash = getsha256sum (&password);

    if (name.compare(user_name) == 0 && passhash.compare(user_passhash) == 0)
        return user_id;

    return 0;
}


uint64_t WebUser::Login (std::string name, std::string password, std::string *returnSSID, std::string client_ip) {
    std::string passhash;
    password = password + user_salt;
    passhash = getsha256sum (&password);

    if (name.compare(user_name) == 0 && passhash.compare(user_passhash) == 0) {
        std::string someid = std::to_string(time(NULL)) + user_name + user_passhash + getrandomtext(32);
        *returnSSID = std::to_string(time(NULL)) + "-" + getsha256sum (&someid);
        WebUserSession session;
        std::string session_id_source = getrandomtext(32);
        session.id = getsha256sum(&session_id_source);
        session.ssid_hash = getsha256sum(returnSSID);
        session.ip = client_ip;
        session.last_used = (int64_t)time(NULL);
        session.saved_last_used = session.last_used;
        sessions.push_back(session);
        return user_id;
    }

    return 0;
}


void WebUser::NewUser (std::string name, std::string password, uint64_t uid, std::string em) {
    user_id = uid;
    sessions.clear();
    user_name = name;
    email = em;
    SetPassword(password);
};


void WebUser::NewUserFromJSON (int64_t newuid, JSONParse jp) {
    std::string psw;
    int64_t id = 0;

    jp.GetValueInt64("uid", &id);
    if (newuid != 0 && id != 0) {
        debug ("Error: uid is set in the parameter(%lld) and in the json string(%lld). Use id in JSON string.\n",newuid, id);
    }
    if (id != 0) user_id = id;
    else user_id = newuid;

    jp.GetValueInt64("uid", &user_id);
    jp.GetValueString("username", &user_name);
    jp.GetValueString("password", &psw);
    jp.GetValueString("email", &email);
    sessions.clear();
    SetPassword(psw);

    if (user_id == 0) {
        debug ("Error: userid is not set.\n");
    }
};




/// @brief Updates the users password, create new salt and password hash
/// @param password plain text password
void WebUser::SetPassword(std::string password) {
    user_salt = getrandomtext(16);
    std::string passsalt = password+user_salt;
    user_passhash = getsha256sum(&passsalt);
};



void WebUser::ResetSessionID() {
    sessions.clear();
};


bool WebUser::RemoveSession(std::string session_id) {
    std::list<WebUserSession>::iterator si;
    for (si = sessions.begin(); si != sessions.end(); ++si) {
        if (si->id == session_id) {
            sessions.erase(si);
            return true;
        }
    }
    return false;
};


JSONParse WebUser::GetJSONUser() {
    JSONParse juser;

    juser.Clear();
    juser.AddObject ("username", user_name);
    juser.AddObject ("password", user_passhash);
    juser.AddObject ("salt", user_salt);
    juser.AddObject ("uid", user_id);
    juser.AddObject ("email", email);
    JSONElement session_array;
    session_array.SetArray("sessions");
    std::list<WebUserSession>::const_iterator si;
    for (si = sessions.begin(); si != sessions.end(); ++si) {
        JSONParse jsession;
        jsession.AddObject("id", si->id);
        jsession.AddObject("SSID", si->ssid_hash);
        jsession.AddObject("ip", si->ip);
        jsession.AddObject("last_used", si->saved_last_used);
        session_array.SetAddArrayEscaped("sessions", jsession.ToString());
    }
    juser.AddObject(session_array);

    return juser;
};

JSONParse WebUser::GetPublicJSON() {
    JSONParse juser;
    juser.AddObject("username", user_name);
    juser.AddObject("uid", user_id);
    juser.AddObject("email", email);
    return juser;
};

JSONParse WebUser::GetDetailJSON() {
    JSONParse juser = GetPublicJSON();
    JSONElement session_array;
    session_array.SetArray("sessions");
    std::list<WebUserSession>::const_iterator si;
    for (si = sessions.begin(); si != sessions.end(); ++si) {
        JSONParse jsession;
        jsession.AddObject("id", si->id);
        jsession.AddObject("ip", si->ip);
        jsession.AddObject("last_used", si->last_used);
        session_array.SetAddArrayEscaped("sessions", jsession.ToString());
    }
    juser.AddObject(session_array);
    return juser;
};


void WebUser::SetUserFromJSON(JSONParse jp) {
    JSONParse jsession;
    std::string legacy_ssid;
    sessions.clear();
    jp.GetValueInt64("uid", &user_id);
    jp.GetValueString("username", &user_name);
    jp.GetValueString("password", &user_passhash);
    jp.GetValueString("salt", &user_salt);
    jp.GetValueString("email", &email);
    for (int i = 0; jp.GetObjectIdx("sessions", i, &jsession); ++i) {
        WebUserSession session;
        jsession.GetValueString("id", &session.id);
        jsession.GetValueString("SSID", &session.ssid_hash);
        jsession.GetValueString("ip", &session.ip);
        jsession.GetValueInt64("last_used", &session.last_used);
        session.saved_last_used = session.last_used;
        if (session.ssid_hash.empty()) continue;
        if (session.id.empty()) session.id = getsha256sum(&session.ssid_hash);
        sessions.push_back(session);
    }
    if (sessions.empty() && jp.GetValueString("SSID", &legacy_ssid) && !legacy_ssid.empty()) {
        WebUserSession session;
        session.id = getsha256sum(&legacy_ssid);
        session.ssid_hash = legacy_ssid;
        sessions.push_back(session);
    }
};


/***************************************************************************************
 * WebUsers
 */

WebUsers::WebUsers() {
    webusers.clear();
};


WebUsers::~WebUsers() {
    webusers.clear();
};


bool WebUsers::isSSIDValid (int64_t uid, std::string ssid) {
    std::list<WebUser>::iterator ui;
    std::string ssidhash = getsha256sum(&ssid);

    for (ui = webusers.begin(); ui != webusers.end(); ++ui) {
        if (uid == ui->GetUID()) {
            return ui->isSSIDValid(ssidhash);
        }
    }

    return false;
};


bool WebUsers::ResetSessionId(int64_t uid) {
    std::list<WebUser>::iterator ui;

    for (ui = webusers.begin(); ui != webusers.end(); ui++)
        if (uid == ui->GetUID()) {
            ui->ResetSessionID();
            SaveUsers();
            return true;
        }

    return false;
};

bool WebUsers::RemoveSession(int64_t uid, std::string session_id) {
    std::list<WebUser>::iterator ui;
    for (ui = webusers.begin(); ui != webusers.end(); ++ui) {
        if (uid == ui->GetUID() && ui->RemoveSession(session_id)) {
            SaveUsers();
            return true;
        }
    }
    return false;
};


bool WebUsers::SetPassword(int64_t uid, std::string password) {
    std::list<WebUser>::iterator ui;

    for (ui = webusers.begin(); ui != webusers.end(); ui++)
        if (uid == ui->GetUID()) {
            ui->SetPassword(password);
            SaveUsers();
            return true;
        }

    return false;
};


bool WebUsers::SetUser(int64_t uid, std::string name, std::string email) {
    std::list<WebUser>::iterator ui;

    for (ui = webusers.begin(); ui != webusers.end(); ui++)
        if (uid == ui->GetUID()) {
            ui->SetEmail(email);
            ui->SetName(name);
            SaveUsers();

            return true;
        }

    return false;
};


bool WebUsers::SetEmail(int64_t uid, std::string email) {
    std::list<WebUser>::iterator ui;

    for (ui = webusers.begin(); ui != webusers.end(); ui++)
        if (uid == ui->GetUID()) {
            ui->SetEmail(email);
            SaveUsers();
            return true;
        }

    return false;
};


bool WebUsers::DeleteUser(int64_t uid) {
    std::list<WebUser>::iterator ui;

    for (ui = webusers.begin(); ui != webusers.end(); ui++)
        if (uid == ui->GetUID()) {
            debug ("delete user: %s\n", ui->GetUsername().c_str());
            webusers.erase(ui);
            SaveUsers();

            return true;
        }

    debug ("user id %ld not found\n", uid);
    return false;
};


uint64_t WebUsers::Login (std::string name, std::string password, std::string *returnSSID, std::string client_ip) {
    std::list<WebUser>::iterator ui;
    uint64_t uid;

    if (returnSSID == NULL) errorexit("returnSSID not set\n");

    for (ui = webusers.begin(); ui != webusers.end(); ui++) {
        if ((uid = ui->Login(name, password, returnSSID, client_ip)) != 0) {
            SaveUsers();
            return uid;
        }
    }
    return 0;
};


uint64_t WebUsers::Login (std::string name, std::string password) {
    std::list<WebUser>::iterator ui;
    uint64_t uid;

    for (ui = webusers.begin(); ui != webusers.end(); ui++) {
        if ((uid = ui->Login(name, password)) != 0) return uid;
    }
    return 0;
};


bool WebUsers::NewUserFromJSON (JSONParse jp) {
    std::list<WebUser>::iterator ui;
    std::string name = "";
    int64_t uid = webusers.size()+1;

    jp.GetValueString("name", &name);
    if (name.length() == 0) {
        debug ("could not add user without a name\n");
        return false;
    }
    
    for (ui = webusers.begin(); ui != webusers.end(); ui++)
        if (name.compare(ui->GetUsername()) == 0) {
            debug ("username already used.\n");
            return false;
        }
    
    WebUser u;
    u.NewUserFromJSON(uid, jp);
    webusers.push_back(u);

    return true;
};


bool WebUsers::NewUser (std::string name, std::string pass, std::string email) {
    if (name.empty() || pass.length() < 5) return false;

    std::list<WebUser>::iterator ui;
    for (ui = webusers.begin(); ui != webusers.end(); ++ui)
        if (name == ui->GetUsername()) return false;

    WebUser u;
    u.NewUser(name, pass, webusers.size()+1, email);
    webusers.push_back(u);
    SaveUsers();
    return true;
};

bool WebUsers::SetupInitialUser(std::string password) {
    if (!webusers.empty() || password.length() < 8) return false;
    return NewUser("admin", password);
};



void WebUsers::LoadUsers() {
    debug("");
    webusers.clear();

    WebUser u;
    JSONParse jp;
    JSONParse juser;
    int i;

    debug ("Loading users from %s", config.Get_UserFile().c_str());
    jp.LoadFromFile (config.Get_UserFile());
    for (i = 0; jp.GetObjectIdx("users", i, &juser); i++) {
        u.SetUserFromJSON(juser);
        webusers.push_back(u);
    }

    if (webusers.size() == 0)
        debug ("No users found; initial setup is required.");
    else debug ("%d Users Loaded", webusers.size());
};


void WebUsers::SaveUsers() {
    debug("");
    std::list<WebUser>::iterator ui;
    JSONParse jp;
    JSONElement je;
    int i;

    jp.Clear();
    je.type = JSON_T_ARRAY;
    je.name = "users";
    for (i = 0, ui = webusers.begin(); ui != webusers.end(); ui++, i++) {
        if (i > 0) je.value += ",";
        je.value += ui->GetJSONUser().ToString();
    }
    jp.AddObject (je);
    jp.SaveToFile(config.Get_UserFile());
};

void WebUsers::SaveLastUsed() {
    bool changed = false;
    std::list<WebUser>::iterator ui;
    for (ui = webusers.begin(); ui != webusers.end(); ++ui)
        if (ui->SaveLastUsed()) changed = true;
    if (changed) SaveUsers();
};


int64_t WebUsers::CheckSSIDAndGetUID(std::string cookieSSID) {
    std::size_t i;
    uint64_t uid = 0;

    if ((i = cookieSSID.find(' ')) == std::string::npos) return 0;
    uid = atoll (cookieSSID.substr(0, i).c_str());
    if (isSSIDValid(uid, cookieSSID.substr(i+1, std::string::npos))) return uid;    
    
    return 0;
};


int64_t WebUsers::CheckAuthorization(std::string authline) {
    std::list<WebUser>::iterator ui;
    uint64_t uid;
    std::string name;
    std::string pass;
    char *buffer = NULL;
    char *c;
    int bufferlen = 0;

    if (string_to_lower(authline).find("basic ") == 0) {
        if (base64decode(authline.substr(6, std::string::npos), &buffer, &bufferlen) == 0) return 0;
        if ((c = strchr(buffer, ':')) == NULL) return 0;
        *c = 0;
        name = buffer;
        pass = c+1;
        for (ui = webusers.begin(); ui != webusers.end(); ui++) {
            if ((uid = ui->Login(name, pass)) != 0) return uid;
        }
    }
    return 0;
};


void WebUsers::GetUsers(JSONParse *jp, int start, int max) {
    std::list<WebUser>::iterator ui;
    JSONElement je;
    int i, ji;

    je.type = JSON_T_ARRAY;
    je.name = "users";
    for (i = 0, ji = 0, ui = webusers.begin(); ui != webusers.end(); ui++, i++) {
        debug ("start:%d max:%d i:%d name:%s", start, max, i, ui->GetUsername().c_str());
        if (i >= start && i-start < max) {
            if (ji++ > 0) je.value += ",";
            je.value += ui->GetPublicJSON().ToString();
        }
    }
    jp->AddObject ("users_start", start);
    jp->AddObject ("users_end", i);
    jp->AddObject ("users_count", (int64_t) webusers.size());
    jp->AddObject (je);
};


bool WebUsers::GetUser(int64_t uid, JSONParse *jp) {
    std::list<WebUser>::iterator ui;
    for (ui = webusers.begin(); ui != webusers.end(); ++ui) {
        if (uid == ui->GetUID()) {
            jp->Set(ui->GetDetailJSON().ToString());
            return true;
        }
    }
    return false;
};

