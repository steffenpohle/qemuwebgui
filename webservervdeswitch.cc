#include "qemuwebgui.h"
#include "webserver.h"

namespace {

std::string bufferToString(Buffer buffer) {
    if (buffer.getSize() == 0) return "";
    return std::string(buffer.getData(), buffer.getSize());
}

std::string jsonStringValue(const std::string& value) {
    static const char hex[] = "0123456789abcdef";
    std::string escaped = "\"";
    for (std::string::const_iterator character = value.begin();
         character != value.end(); ++character) {
        const unsigned char byte = static_cast<unsigned char>(*character);
        switch (byte) {
            case '"': escaped += "\\\""; break;
            case '\\': escaped += "\\\\"; break;
            case '\b': escaped += "\\b"; break;
            case '\f': escaped += "\\f"; break;
            case '\n': escaped += "\\n"; break;
            case '\r': escaped += "\\r"; break;
            case '\t': escaped += "\\t"; break;
            default:
                if (byte < 0x20) {
                    escaped += "\\u00";
                    escaped += hex[byte >> 4];
                    escaped += hex[byte & 0x0f];
                } else {
                    escaped += static_cast<char>(byte);
                }
                break;
        }
    }
    escaped += '"';
    return escaped;
}

void addJsonString(JSONParse& object, const std::string& name,
                   const std::string& value) {
    JSONElement element;
    element.SetObject(name, jsonStringValue(value));
    object.AddObject(element);
}

} // namespace

int MyWebServer::API_GetVDESwitches(WebRequestBuffer *rqbuffer,
                                    WebServerClient *webclient) {
    JSONParse response;
    if (!LoadVDESwitches()) {
        response.AddObject("result", "error");
        if (webclient->SendResponseData(rqbuffer, response.ToString(), "") != 1) return 0;
        return 1;
    }

    JSONElement switches;
    switches.SetArray("switches");
    for (std::list<VDESwitch>::iterator networkSwitch = vdeSwitches.begin();
         networkSwitch != vdeSwitches.end(); ++networkSwitch) {
        JSONParse switchInfo;
        JSONParse switchConfig = *networkSwitch->getConfig();
        std::string name;
        switchConfig.GetValueString("name", &name);
        switchInfo.AddObject("name", name);
        switchInfo.AddObject("running", networkSwitch->isRunning() ? 1 : 0);
        switchInfo.AddObject("exitCode", networkSwitch->getExitCode());
        switchInfo.AddObject("restartCount", networkSwitch->getRestartCount());
        addJsonString(switchInfo, "stdout",
                      bufferToString(networkSwitch->getStdOutBuffer()));
        addJsonString(switchInfo, "stderr",
                      bufferToString(networkSwitch->getStdErrBuffer()));
        switchInfo.AddObject("config", switchConfig);

        JSONElement plugs;
        plugs.SetArray("plugs");
        JSONParse plugConfig;
        for (int plugIndex = 0;
             switchConfig.GetObjectIdx("plugs", plugIndex, &plugConfig);
             ++plugIndex) {
            JSONParse plugInfo;
            std::string plugName;
            plugConfig.GetValueString("name", &plugName);
            plugInfo.AddObject("name", plugName);
            plugInfo.AddObject("running",
                               networkSwitch->isPlugRunning(plugName) ? 1 : 0);
            plugInfo.AddObject("exitCode",
                               networkSwitch->getPlugExitCode(plugName));
            addJsonString(plugInfo, "stdout",
                          bufferToString(networkSwitch->getPlugStdOutBuffer(plugName)));
            addJsonString(plugInfo, "stderr",
                          bufferToString(networkSwitch->getPlugStdErrBuffer(plugName)));
            plugInfo.AddObject("config", plugConfig);
            plugs.SetAddArrayEscaped("plugs", plugInfo.ToString());
        }
        switchInfo.AddObject(plugs);
        switches.SetAddArrayEscaped("switches", switchInfo.ToString());
    }
    response.AddObject(switches);
    if (webclient->SendResponseData(rqbuffer, response.ToString(), "") != 1) return 0;
    return 1;
}

int MyWebServer::API_SetVDESwitches(WebRequestBuffer *rqbuffer,
                                    WebServerClient *webclient,
                                    JSONParse *jp) {
    JSONParse response;
    const bool success = SetVDESwitches(jp);
    response.AddObject("result", success ? "success" : "error");
    if (!success) {
        addJsonString(response, "message",
            "Could not save switch settings. Stop the switch and its plugs before "
            "changing a keep-running switch configuration.");
    }
    if (webclient->SendResponseData(rqbuffer, response.ToString(), "") != 1) return 0;
    return 1;
}

int MyWebServer::API_ControlVDESwitch(WebRequestBuffer *rqbuffer,
                                      WebServerClient *webclient,
                                      JSONParse *jp, bool start) {
    JSONParse response;
    std::string name;
    const bool success = jp != nullptr &&
                         jp->GetValueString("name", &name) &&
                         ControlVDESwitch(name, start);

    response.AddObject("result", success ? "success" : "error");
    if (webclient->SendResponseData(rqbuffer, response.ToString(), "") != 1) return 0;
    return 1;
}

int MyWebServer::API_ControlVDESwitchPlug(WebRequestBuffer *rqbuffer,
                                          WebServerClient *webclient,
                                          JSONParse *jp, bool start) {
    JSONParse response;
    std::string switchName;
    std::string plugName;
    const bool success = jp != nullptr &&
                         jp->GetValueString("name", &switchName) &&
                         jp->GetValueString("plug", &plugName) &&
                         ControlVDESwitchPlug(switchName, plugName, start);

    response.AddObject("result", success ? "success" : "error");
    if (webclient->SendResponseData(rqbuffer, response.ToString(), "") != 1) return 0;
    return 1;
}

int MyWebServer::API_GetSSHKey(WebRequestBuffer *rqbuffer,
                               WebServerClient *webclient) {
    JSONParse response;
    std::string publicKey;
    response.AddObject("result", "success");
    response.AddObject("available", GetSSHPublicKey(publicKey) ? 1 : 0);
    response.AddObject("public_key", publicKey);
    if (webclient->SendResponseData(rqbuffer, response.ToString(), "") != 1) return 0;
    return 1;
}

int MyWebServer::API_CreateSSHKey(WebRequestBuffer *rqbuffer,
                                  WebServerClient *webclient) {
    JSONParse response;
    std::string publicKey;
    const bool created = CreateSSHKey(publicKey);
    response.AddObject("result", created ? "success" : "error");
    response.AddObject("public_key", publicKey);
    if (webclient->SendResponseData(rqbuffer, response.ToString(), "") != 1) return 0;
    return 1;
}

int MyWebServer::API_FetchSSHHostKey(WebRequestBuffer *rqbuffer,
                                     WebServerClient *webclient,
                                     JSONParse *jp) {
    JSONParse response;
    std::string host;
    std::string publicKey;
    std::string error;
    int port = 0;
    const bool success = jp != nullptr &&
                         jp->GetValueString("host", &host) &&
                         jp->GetValueInt("port", &port) &&
                         FetchSSHHostKey(host, port, publicKey, error);

    response.AddObject("result", success ? "success" : "error");
    if (success) {
        addJsonString(response, "public_key", publicKey);
        response.AddObject("message",
                           "Key fetched but not trusted. Verify it before adding.");
    } else {
        addJsonString(response, "message", error.empty()
            ? "Could not fetch the SSH host key." : error);
    }
    if (webclient->SendResponseData(rqbuffer, response.ToString(), "") != 1) return 0;
    return 1;
}

int MyWebServer::API_AddSSHHostKey(WebRequestBuffer *rqbuffer,
                                   WebServerClient *webclient,
                                   JSONParse *jp) {
    JSONParse response;
    std::string host;
    std::string publicKey;
    std::string error;
    int port = 0;
    const bool success = jp != nullptr &&
                         jp->GetValueString("host", &host) &&
                         jp->GetValueInt("port", &port) &&
                         jp->GetValueString("public_key", &publicKey) &&
                         AddSSHHostKey(host, port, publicKey, error);

    response.AddObject("result", success ? "success" : "error");
    if (success) {
        response.AddObject("message", "SSH host key added.");
    } else {
        addJsonString(response, "message", error.empty()
            ? "Could not add the SSH host key." : error);
    }
    if (webclient->SendResponseData(rqbuffer, response.ToString(), "") != 1) return 0;
    return 1;
}
