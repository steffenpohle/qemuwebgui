#include "qemuwebgui.h"
#include "webserver.h"

int MyWebServer::API_GetDisks(WebRequestBuffer *rqbuffer,
                              WebServerClient *webclient) {
    JSONParse response;
    if (GetQEMUDiskImages(&response)) response.AddObject("result", "success");
    else response.AddObject("result", "error");
    if (webclient->SendResponseData(rqbuffer, response.ToString(), "") != 1) return 0;
    return 1;
}

int MyWebServer::API_DeleteDisk(WebRequestBuffer *rqbuffer,
                                WebServerClient *webclient, JSONParse *jp) {
    JSONParse response;
    std::string name;
    const bool deleted = jp != nullptr &&
        jp->GetValueString("name", &name) && DeleteQEMUDisk(name);
    response.AddObject("result", deleted ? "success" : "error");
    if (!deleted) {
        response.AddObject("message",
            "Could not delete the disk image. Ensure no VM uses it, all VMs "
            "are stopped, and the disk folder is writable.");
    }
    if (webclient->SendResponseData(rqbuffer, response.ToString(), "") != 1) return 0;
    return 1;
}

int MyWebServer::API_CopyDisk(WebRequestBuffer *rqbuffer,
                              WebServerClient *webclient, JSONParse *jp) {
    JSONParse response;
    std::string name;
    std::string copyName;
    const bool copied = jp != nullptr &&
        jp->GetValueString("name", &name) &&
        jp->GetValueString("new_name", &copyName) &&
        CopyQEMUDisk(name, copyName);
    response.AddObject("result", copied ? "success" : "error");
    if (copied) {
        response.AddObject("name", copyName);
    } else {
        response.AddObject("message",
            "Could not copy the disk image. Choose a unique filename with "
            "the same disk format, ensure all VMs are stopped, and verify "
            "qemu-img is installed and the disk folder is writable.");
    }
    if (webclient->SendResponseData(rqbuffer, response.ToString(), "") != 1) return 0;
    return 1;
}

int MyWebServer::API_RenameDisk(WebRequestBuffer *rqbuffer,
                                WebServerClient *webclient, JSONParse *jp) {
    JSONParse response;
    std::string name;
    std::string newName;
    const bool renamed = jp != nullptr &&
        jp->GetValueString("name", &name) &&
        jp->GetValueString("new_name", &newName) &&
        RenameQEMUDisk(name, newName);
    response.AddObject("result", renamed ? "success" : "error");
    if (renamed) {
        response.AddObject("name", newName);
    } else {
        response.AddObject("message",
            "Could not rename the disk image. It must not be used by any VM; "
            "choose a unique filename with the same disk format.");
    }
    if (webclient->SendResponseData(rqbuffer, response.ToString(), "") != 1) return 0;
    return 1;
}

int MyWebServer::API_ResizeDisk(WebRequestBuffer *rqbuffer,
                                WebServerClient *webclient, JSONParse *jp) {
    JSONParse response;
    std::string name;
    int sizeGiB = 0;
    const bool resized = jp != nullptr &&
        jp->GetValueString("name", &name) &&
        jp->GetValueInt("size_gib", &sizeGiB) &&
        ResizeQEMUDisk(name, sizeGiB);
    response.AddObject("result", resized ? "success" : "error");
    if (!resized) {
        response.AddObject("message",
            "Could not resize the disk. Ensure it is not attached to a VM, "
            "no VM is running, qemu-img is installed, and the new size is "
            "between 1 and 1024 GiB and not smaller than its current size.");
    }
    if (webclient->SendResponseData(rqbuffer, response.ToString(), "") != 1) return 0;
    return 1;
}
