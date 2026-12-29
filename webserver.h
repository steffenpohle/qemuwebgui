
#ifndef _WEBSERVER_H_
#define _WEBSERVER_H_

#include <UDPTCPNetwork.h>
#include "webusers.h"

#define DEFAULT_COOKIE_EXPIREDAYS 30

extern void *webserver_thread(void *ignored_argument);

class MyWebServer : public WebServer {
    private:
        WebUsers users;

        int ProcessLogin (WebRequestBuffer *rqbuffer, WebServerClient *webclient, JSONParse *jp);
        int ProcessLogout (WebRequestBuffer *rqbuffer, WebServerClient *webclient, JSONParse *jp);

        int API_GetUsers(WebRequestBuffer *rqbuffer, WebServerClient *webclient, JSONParse *jp);
        int API_GetUser(WebRequestBuffer *rqbuffer, WebServerClient *webclient, JSONParse *jp);
        int API_SetUser(WebRequestBuffer *rqbuffer, WebServerClient *webclient, JSONParse *jp);
        int API_SetPassword(WebRequestBuffer *rqbuffer, WebServerClient *webclient, JSONParse *jp);
        int API_Setup(WebRequestBuffer *rqbuffer, WebServerClient *webclient, JSONParse *jp);
        int API_DelUser(WebRequestBuffer *rqbuffer, WebServerClient *webclient, JSONParse *jp);
        int API_DelSession(WebRequestBuffer *rqbuffer, WebServerClient *webclient, JSONParse *jp);
        int API_DelSessions(WebRequestBuffer *rqbuffer, WebServerClient *webclient, JSONParse *jp);
        int API_AddUser(WebRequestBuffer *rqbuffer, WebServerClient *webclient, JSONParse *jp);
        int API_GetSettings(WebRequestBuffer *rqbuffer, WebServerClient *webclient, JSONParse *jp);
        int API_SetDebug(WebRequestBuffer *rqbuffer, WebServerClient *webclient,
                         JSONParse *jp);
        int API_GetVDESwitches(WebRequestBuffer *rqbuffer, WebServerClient *webclient);
        int API_SetVDESwitches(WebRequestBuffer *rqbuffer, WebServerClient *webclient, JSONParse *jp);
        int API_ControlVDESwitch(WebRequestBuffer *rqbuffer, WebServerClient *webclient,
                                 JSONParse *jp, bool start);
        int API_ControlVDESwitchPlug(WebRequestBuffer *rqbuffer,
                                     WebServerClient *webclient,
                                     JSONParse *jp, bool start);
        int API_GetQEMUs(WebRequestBuffer *rqbuffer, WebServerClient *webclient);
        int API_GetQEMUArchitectures(WebRequestBuffer *rqbuffer,
                                     WebServerClient *webclient);
        int API_GetQEMUMachines(WebRequestBuffer *rqbuffer,
                                WebServerClient *webclient, JSONParse *jp);
        int API_SetQEMUs(WebRequestBuffer *rqbuffer, WebServerClient *webclient,
                         JSONParse *jp);
        int API_ControlQEMU(WebRequestBuffer *rqbuffer, WebServerClient *webclient,
                            JSONParse *jp, bool start);
        int API_VNCConnect(WebRequestBuffer *rqbuffer,
                           WebServerClient *webclient, JSONParse *jp);
        int API_VNCFrame(WebRequestBuffer *rqbuffer,
                         WebServerClient *webclient, JSONParse *jp);
        int API_VNCInput(WebRequestBuffer *rqbuffer,
                         WebServerClient *webclient, JSONParse *jp);
        int API_VNCDisconnect(WebRequestBuffer *rqbuffer,
                              WebServerClient *webclient, JSONParse *jp);
        int API_GetQEMUImages(WebRequestBuffer *rqbuffer,
                              WebServerClient *webclient);
        int API_CreateQEMUDisk(WebRequestBuffer *rqbuffer,
                               WebServerClient *webclient, JSONParse *jp);
        int API_GetDisks(WebRequestBuffer *rqbuffer, WebServerClient *webclient);
        int API_DeleteDisk(WebRequestBuffer *rqbuffer, WebServerClient *webclient,
                           JSONParse *jp);
        int API_CopyDisk(WebRequestBuffer *rqbuffer, WebServerClient *webclient,
                         JSONParse *jp);
        int API_RenameDisk(WebRequestBuffer *rqbuffer, WebServerClient *webclient,
                           JSONParse *jp);
        int API_ResizeDisk(WebRequestBuffer *rqbuffer, WebServerClient *webclient,
                           JSONParse *jp);
        int API_GetISOs(WebRequestBuffer *rqbuffer, WebServerClient *webclient);
        int API_GetSSHKey(WebRequestBuffer *rqbuffer, WebServerClient *webclient);
        int API_CreateSSHKey(WebRequestBuffer *rqbuffer, WebServerClient *webclient);
        int API_FetchSSHHostKey(WebRequestBuffer *rqbuffer,
                                WebServerClient *webclient, JSONParse *jp);
        int API_AddSSHHostKey(WebRequestBuffer *rqbuffer,
                              WebServerClient *webclient, JSONParse *jp);
    protected:
    public:
        int HandleRequest (WebRequestBuffer *requestbuffer, WebServerClient *webclient);
        void LoadUsers() { users.LoadUsers(); };
        void SaveUsers() { users.SaveUsers(); };
        void SaveLastUsed() { users.SaveLastUsed(); };
};

#endif
