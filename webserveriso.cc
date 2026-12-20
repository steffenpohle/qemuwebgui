#include "qemuwebgui.h"
#include "webserver.h"

int MyWebServer::API_GetISOs(WebRequestBuffer *rqbuffer,
                             WebServerClient *webclient) {
    JSONParse response;
    if (GetQEMUISOImages(&response)) response.AddObject("result", "success");
    else response.AddObject("result", "error");
    if (webclient->SendResponseData(rqbuffer, response.ToString(), "") != 1) return 0;
    return 1;
}
