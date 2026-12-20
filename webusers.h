

#ifndef _USERS_H_
#define _USERS_H_

#include <stdio.h>
#include <stdlib.h>
#include <UDPTCPNetwork.h>

struct WebUserSession {
    std::string id;
    std::string ssid_hash;
    std::string ip;
    int64_t last_used = 0;
    int64_t saved_last_used = 0;
};

class WebUser {
    private:
        int64_t user_id;
        std::list<WebUserSession> sessions;
        std::string user_name;
        std::string user_passhash;
        std::string user_salt;
        std::string email;
    public:

        WebUser();
        ~WebUser();

        uint64_t Login (std::string name, std::string password, std::string *returnSSID, std::string client_ip = "");
        uint64_t Login (std::string name, std::string password);
        bool isSSIDValid(std::string ssidhash);
        bool SaveLastUsed();
        void NewUser (std::string name, std::string passhash, uint64_t uid, std::string em);
        void NewUserFromJSON (int64_t newuid, JSONParse jp);
        void SetPassword(std::string password);
        void ResetSessionID();
        bool RemoveSession(std::string session_id);
        void SetEmail (std::string e) { email = e; };
        void SetName (std::string n) { user_name = n; };

        JSONParse GetJSONUser();
        JSONParse GetPublicJSON();
        JSONParse GetDetailJSON();
        void SetUserFromJSON(JSONParse jp);

        int64_t GetUID()            { return user_id; };
        std::string GetUsername()   { return user_name; };
        std::string GetPassHash()   { return user_passhash; };
        std::string GetSalt()       { return user_salt; };
        std::string GetEmail()      { return email; }
};


class WebUsers {
    private:
        std::string usersfile;
        std::list<WebUser> webusers;
    public:
        WebUsers();
        ~WebUsers();

        uint64_t Login (std::string name, std::string pass, std::string *returnSSID, std::string client_ip = "");
        uint64_t Login (std::string name, std::string pass);
        bool isSSIDValid(int64_t uid, std::string ssid);
        int64_t CheckSSIDAndGetUID(std::string cookieSSID);
        int64_t CheckAuthorization(std::string authline);

        bool NewUser (std::string name, std::string pass, std::string email = "");
        bool SetupInitialUser(std::string password);
        bool NeedsSetup() const { return webusers.empty(); };
        bool NewUserFromJSON (JSONParse jp);
        bool DeleteUser (int64_t uid);
        bool ResetSessionId (int64_t uid);
        bool RemoveSession (int64_t uid, std::string session_id);
        bool SetPassword (int64_t uid, std::string password);
        bool SetEmail (int64_t uid, std::string email);
        bool SetUser (int64_t uid, std::string name, std::string email);

        void GetUsers(JSONParse *jp, int start, int max);
        bool GetUser(int64_t uid, JSONParse *jp);

        void LoadUsers();
        void SaveUsers();
        void SaveLastUsed();
};

#endif
