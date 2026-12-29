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

int MyWebServer::API_GetQEMUs(WebRequestBuffer *rqbuffer,
                              WebServerClient *webclient) {
    JSONParse response;
    if (!LoadQEMUs()) {
        response.AddObject("result", "error");
        if (webclient->SendResponseData(rqbuffer, response.ToString(), "") != 1) return 0;
        return 1;
    }

    JSONElement machines;
    machines.SetArray("machines");
    for (std::list<QEMU>::iterator machine = qemus.begin();
         machine != qemus.end(); ++machine) {
        JSONParse machineInfo;
        JSONParse machineConfig = *machine->getConfig();
        std::string name;
        machineConfig.GetValueString("name", &name);
        machineInfo.AddObject("name", name);
        machineInfo.AddObject("running", machine->IsRunning() ? 1 : 0);
        machineInfo.AddObject("exitCode", machine->GetExitCode());
        machineInfo.AddObject("restartCount", machine->GetRestartCount());
        std::string commandLine = machine->GenerateQEMUCmd();
        const std::string arguments = machine->GenerateQEMUArgs();
        if (!arguments.empty()) commandLine += " " + arguments;
        addJsonString(machineInfo, "commandLine", commandLine);
        addJsonString(machineInfo, "stdout",
                      bufferToString(machine->GetStdOutBuffer()));
        addJsonString(machineInfo, "stderr",
                      bufferToString(machine->GetStdErrBuffer()));
        machineInfo.AddObject("config", machineConfig);
        machines.SetAddArrayEscaped("machines", machineInfo.ToString());
    }
    response.AddObject(machines);
    if (webclient->SendResponseData(rqbuffer, response.ToString(), "") != 1) return 0;
    return 1;
}

int MyWebServer::API_GetQEMUArchitectures(WebRequestBuffer *rqbuffer,
                                         WebServerClient *webclient) {
    JSONParse response;
    if (GetQEMUArchitectures(&response)) {
        response.AddObject("result", "success");
    } else {
        response.AddObject("result", "error");
        addJsonString(response, "message",
            "Could not scan /usr/bin for executable QEMU system binaries.");
    }
    if (webclient->SendResponseData(rqbuffer, response.ToString(), "") != 1) return 0;
    return 1;
}

int MyWebServer::API_GetQEMUMachines(WebRequestBuffer *rqbuffer,
                                    WebServerClient *webclient, JSONParse *jp) {
    JSONParse response;
    std::string architecture;
    if (jp != nullptr && jp->GetValueString("architecture", &architecture) &&
        GetQEMUMachines(architecture, &response)) {
        response.AddObject("result", "success");
    } else {
        response.AddObject("result", "error");
        addJsonString(response, "message",
            "Could not load QEMU machine types for the selected architecture.");
    }
    if (webclient->SendResponseData(rqbuffer, response.ToString(), "") != 1) return 0;
    return 1;
}

int MyWebServer::API_SetQEMUs(WebRequestBuffer *rqbuffer,
                              WebServerClient *webclient, JSONParse *jp) {
    JSONParse response;
    const bool success = SetQEMUs(jp);
    response.AddObject("result", success ? "success" : "error");
    if (!success) {
        addJsonString(response, "message",
            "Could not save VM settings. Check the VNC settings and password, "
            "image selections, and disk storage. Stop all VMs before deleting an "
            "image, and stop the VM before changing its keep-running setting or "
            "renaming or deleting it.");
    }
    if (webclient->SendResponseData(rqbuffer, response.ToString(), "") != 1) return 0;
    return 1;
}

int MyWebServer::API_ControlQEMU(WebRequestBuffer *rqbuffer,
                                 WebServerClient *webclient, JSONParse *jp,
                                 bool start) {
    JSONParse response;
    std::string name;
    const bool success = jp != nullptr &&
                         jp->GetValueString("name", &name) &&
                         ControlQEMU(name, start);
    response.AddObject("result", success ? "success" : "error");
    if (webclient->SendResponseData(rqbuffer, response.ToString(), "") != 1) return 0;
    return 1;
}

int MyWebServer::API_GetQEMUImages(WebRequestBuffer *rqbuffer,
                                   WebServerClient *webclient) {
    JSONParse response;
    if (GetQEMUImages(&response)) response.AddObject("result", "success");
    else {
        response.AddObject("result", "error");
        addJsonString(response, "message",
            "Could not read the configured VM disk and ISO folders.");
    }
    if (webclient->SendResponseData(rqbuffer, response.ToString(), "") != 1) return 0;
    return 1;
}

int MyWebServer::API_CreateQEMUDisk(WebRequestBuffer *rqbuffer,
                                    WebServerClient *webclient, JSONParse *jp) {
    JSONParse response;
    JSONParse disk;
    std::string vmName;
    std::string size;
    std::string format;
    int diskIndex = -1;
    bool validRequest = jp != nullptr &&
        jp->GetValueString("vm_name", &vmName) &&
        jp->GetValueInt("disk_index", &diskIndex);
    if (validRequest && !jp->GetValueString("size", &size)) {
        int sizeGiB = 0;
        validRequest = jp->GetValueInt("size_gib", &sizeGiB);
        if (validRequest) size = std::to_string(sizeGiB) + "G";
    }
    if (validRequest && !jp->GetValueString("format", &format)) {
        format = "qcow2";
    }
    const bool created = validRequest &&
        CreateQEMUDisk(vmName, diskIndex, size, format, &disk);
    response.AddObject("result", created ? "success" : "error");
    if (created) response.AddObject("disk", disk);
    else {
        addJsonString(response, "message",
            "Could not create the disk image. Check that qemu-img is installed, "
            "the size is between 1M and 1024G, the format is supported, "
            "and the VM disk folder is writable.");
    }
    if (webclient->SendResponseData(rqbuffer, response.ToString(), "") != 1) return 0;
    return 1;
}