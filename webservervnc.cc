#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <map>
#include <memory>
#include <mutex>
#include <png.h>
#include <rfb/rfbclient.h>
#include <string>
#include <system_error>
#include <sys/socket.h>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>
#include <vector>

#include "configuration.h"
#include "qemuwebgui.h"
#include "webserver.h"

namespace {

const size_t maxFramebufferPixels = 16 * 1024 * 1024;
const size_t maxQueuedInputs = 512;
const char sessionTag = 0;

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

int sendJson(WebRequestBuffer *rqbuffer, WebServerClient *webclient,
             JSONParse& response) {
    return webclient->SendResponseData(rqbuffer, response.ToString(), "") == 1
        ? 1 : 0;
}

bool validSessionId(const std::string& id) {
    if (id.size() != 32) return false;
    for (std::string::const_iterator character = id.begin();
         character != id.end(); ++character) {
        const unsigned char value = static_cast<unsigned char>(*character);
        if (!((value >= '0' && value <= '9') ||
              (value >= 'a' && value <= 'f'))) return false;
    }
    return true;
}

bool createSessionId(std::string& id) {
    int randomFd = open("/dev/urandom", O_RDONLY);
    if (randomFd < 0) return false;
    unsigned char randomBytes[16];
    size_t received = 0;
    while (received < sizeof(randomBytes)) {
        const ssize_t count = read(randomFd, randomBytes + received,
                                   sizeof(randomBytes) - received);
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) {
            close(randomFd);
            return false;
        }
        received += static_cast<size_t>(count);
    }
    if (close(randomFd) != 0) return false;

    static const char hex[] = "0123456789abcdef";
    id.clear();
    for (size_t index = 0; index < sizeof(randomBytes); ++index) {
        id += hex[randomBytes[index] >> 4];
        id += hex[randomBytes[index] & 0x0f];
    }
    return true;
}

bool readVncPassword(const std::string& id, std::string& password) {
    if (!validSessionId(id)) return false;
    const std::string path =
        config.GetDataDir() + "/qemu-vnc-" + id + ".secret";
    int passwordFd = open(path.c_str(), O_RDONLY | O_NOFOLLOW);
    if (passwordFd < 0) return false;

    struct stat info;
    if (fstat(passwordFd, &info) != 0 || !S_ISREG(info.st_mode) ||
        (info.st_mode & 0077) != 0 || info.st_size < 1 ||
        info.st_size > 8) {
        close(passwordFd);
        return false;
    }

    char buffer[9];
    size_t received = 0;
    while (received < static_cast<size_t>(info.st_size)) {
        const ssize_t count = read(passwordFd, buffer + received,
                                   static_cast<size_t>(info.st_size) - received);
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) {
            close(passwordFd);
            return false;
        }
        received += static_cast<size_t>(count);
    }
    if (close(passwordFd) != 0) return false;
    password.assign(buffer, received);
    return true;
}

std::string base64Encode(const std::vector<unsigned char>& bytes) {
    static const char alphabet[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string encoded;
    encoded.reserve((bytes.size() + 2) / 3 * 4);
    for (size_t index = 0; index < bytes.size(); index += 3) {
        const uint32_t first = bytes[index];
        const uint32_t second = index + 1 < bytes.size() ? bytes[index + 1] : 0;
        const uint32_t third = index + 2 < bytes.size() ? bytes[index + 2] : 0;
        const uint32_t value = (first << 16) | (second << 8) | third;
        encoded += alphabet[(value >> 18) & 0x3f];
        encoded += alphabet[(value >> 12) & 0x3f];
        encoded += index + 1 < bytes.size()
            ? alphabet[(value >> 6) & 0x3f] : '=';
        encoded += index + 2 < bytes.size()
            ? alphabet[value & 0x3f] : '=';
    }
    return encoded;
}

class VncSession {
public:
    VncSession() : client(NULL), frameBuffer(NULL), running(false),
                   connected(false) {
        lastAccess = std::chrono::steady_clock::now();
    }

    ~VncSession() {
        running.store(false);
        if (client != NULL && client->sock >= 0) {
            shutdown(client->sock, SHUT_RDWR);
        }
        if (worker.joinable()) worker.join();
        free(frameBuffer);
        frameBuffer = NULL;
        if (client != NULL) {
            client->frameBuffer = NULL;
            rfbClientCleanup(client);
        }
    }

    bool Connect(int port, const std::string& password) {
        client = rfbGetClient(8, 3, 4);
        if (client == NULL) return false;

        client->programName = "QEmuWebGui";
        client->connectTimeout = 5;
        client->appData.forceTrueColour = TRUE;
        client->appData.requestedDepth = 24;
        client->appData.useRemoteCursor = FALSE;
        client->format.bitsPerPixel = 32;
        client->format.depth = 24;
        client->format.bigEndian = FALSE;
        client->format.trueColour = TRUE;
        client->format.redMax = 255;
        client->format.greenMax = 255;
        client->format.blueMax = 255;
        client->format.redShift = 16;
        client->format.greenShift = 8;
        client->format.blueShift = 0;
        client->MallocFrameBuffer = AllocateFramebuffer;
        client->GetPassword = GetPassword;
        passwordValue = password;
        rfbClientSetClientData(client, const_cast<char*>(&sessionTag), this);

        char program[] = "QEmuWebGui";
        char endpoint[64];
        std::snprintf(endpoint, sizeof(endpoint), "127.0.0.1:%d", port);
        char *arguments[] = { program, endpoint, NULL };
        int argumentCount = 2;
        if (!rfbInitClient(client, &argumentCount, arguments)) {
            // rfbInitClient() runs rfbClientCleanup() itself on failure.
            client = NULL;
            free(frameBuffer);
            frameBuffer = NULL;
            return false;
        }

        connected = true;
        running.store(true);
        try {
            worker = std::thread(&VncSession::ProcessServerMessages, this);
        } catch (const std::system_error&) {
            connected = false;
            running.store(false);
            return false;
        }
        return true;
    }

    void Touch() {
        std::lock_guard<std::mutex> lock(mutex);
        lastAccess = std::chrono::steady_clock::now();
    }

    bool IsExpired(std::chrono::steady_clock::time_point now) {
        std::lock_guard<std::mutex> lock(mutex);
        return now - lastAccess > std::chrono::minutes(2);
    }

    bool QueuePointer(int x, int y, int buttonMask) {
        std::lock_guard<std::mutex> lock(mutex);
        if (!connected || x < 0 || y < 0 || x >= client->width ||
            y >= client->height || buttonMask < 0 || buttonMask > 31) {
            return false;
        }
        Input input;
        input.type = Input::POINTER;
        input.x = x;
        input.y = y;
        input.value = buttonMask;
        return QueueInput(input);
    }

    bool QueueKey(uint32_t key, bool down) {
        std::lock_guard<std::mutex> lock(mutex);
        if (!connected || key == 0 || key > 0x1fffffff) return false;
        Input input;
        input.type = Input::KEY;
        input.value = static_cast<int>(key);
        input.down = down;
        return QueueInput(input);
    }

    bool GetPng(std::vector<unsigned char>& pngBytes, int& width, int& height,
                std::string& error) {
        std::lock_guard<std::mutex> lock(mutex);
        if (!connected || client == NULL || client->frameBuffer == NULL) {
            error = "The VNC connection is no longer available.";
            return false;
        }

        width = client->width;
        height = client->height;
        const int bytesPerPixel = (client->format.bitsPerPixel + 7) / 8;
        if (width < 1 || height < 1 ||
            static_cast<size_t>(width) * static_cast<size_t>(height) >
                maxFramebufferPixels ||
            bytesPerPixel < 1 || bytesPerPixel > 4 ||
            !client->format.trueColour) {
            error = "The VNC server sent an unsupported framebuffer format.";
            return false;
        }

        std::vector<unsigned char> rgba(
            static_cast<size_t>(width) * static_cast<size_t>(height) * 4);
        for (size_t pixelIndex = 0;
             pixelIndex < static_cast<size_t>(width) * height; ++pixelIndex) {
            uint32_t pixel = 0;
            const uint8_t *source =
                client->frameBuffer + pixelIndex * bytesPerPixel;
            if (client->format.bigEndian) {
                for (int byte = 0; byte < bytesPerPixel; ++byte) {
                    pixel = (pixel << 8) | source[byte];
                }
            } else {
                for (int byte = 0; byte < bytesPerPixel; ++byte) {
                    pixel |= static_cast<uint32_t>(source[byte]) << (byte * 8);
                }
            }
            const size_t offset = pixelIndex * 4;
            rgba[offset] = ScaleChannel(pixel, client->format.redShift,
                                        client->format.redMax);
            rgba[offset + 1] = ScaleChannel(pixel, client->format.greenShift,
                                            client->format.greenMax);
            rgba[offset + 2] = ScaleChannel(pixel, client->format.blueShift,
                                            client->format.blueMax);
            rgba[offset + 3] = 255;
        }

        png_image image;
        std::memset(&image, 0, sizeof(image));
        image.version = PNG_IMAGE_VERSION;
        image.width = static_cast<png_uint_32>(width);
        image.height = static_cast<png_uint_32>(height);
        image.format = PNG_FORMAT_RGBA;
        png_alloc_size_t pngSize = 0;
        if (!png_image_write_to_memory(&image, NULL, &pngSize, 0,
                                       &rgba[0], 0, NULL) || pngSize == 0) {
            error = "Could not encode the VNC framebuffer.";
            return false;
        }
        pngBytes.resize(static_cast<size_t>(pngSize));
        if (!png_image_write_to_memory(&image, &pngBytes[0], &pngSize, 0,
                                       &rgba[0], 0, NULL)) {
            error = "Could not encode the VNC framebuffer.";
            return false;
        }
        pngBytes.resize(static_cast<size_t>(pngSize));
        return true;
    }

private:
    struct Input {
        enum Type { POINTER, KEY } type;
        int x;
        int y;
        int value;
        bool down;
    };

    static uint8_t ScaleChannel(uint32_t pixel, uint8_t shift, uint16_t max) {
        if (max == 0) return 0;
        const uint32_t value = (pixel >> shift) & max;
        return static_cast<uint8_t>((value * 255 + max / 2) / max);
    }

    static rfbBool AllocateFramebuffer(rfbClient *client) {
        if (client->width < 1 || client->height < 1 ||
            static_cast<size_t>(client->width) *
                static_cast<size_t>(client->height) > maxFramebufferPixels) {
            return FALSE;
        }
        const size_t bytesPerPixel =
            static_cast<size_t>((client->format.bitsPerPixel + 7) / 8);
        if (bytesPerPixel < 1 || bytesPerPixel > 4) return FALSE;
        const size_t size = static_cast<size_t>(client->width) *
            static_cast<size_t>(client->height) * bytesPerPixel;
        uint8_t *framebuffer = static_cast<uint8_t*>(calloc(size, 1));
        if (framebuffer == NULL) return FALSE;
        VncSession *session = static_cast<VncSession*>(
            rfbClientGetClientData(client, const_cast<char*>(&sessionTag)));
        if (session == NULL) {
            free(framebuffer);
            return FALSE;
        }
        free(session->frameBuffer);
        session->frameBuffer = framebuffer;
        client->frameBuffer = framebuffer;
        return TRUE;
    }

    static char *GetPassword(rfbClient *client) {
        VncSession *session = static_cast<VncSession*>(
            rfbClientGetClientData(client, const_cast<char*>(&sessionTag)));
        if (session == NULL || session->passwordValue.empty()) return NULL;
        return strdup(session->passwordValue.c_str());
    }

    bool QueueInput(const Input& input) {
        if (input.type == Input::POINTER && !inputs.empty() &&
            inputs.back().type == Input::POINTER) {
            inputs.back() = input;
            return true;
        }
        if (inputs.size() >= maxQueuedInputs) return false;
        inputs.push_back(input);
        return true;
    }

    void ProcessServerMessages() {
        while (running.load()) {
            std::vector<Input> pending;
            {
                std::lock_guard<std::mutex> lock(mutex);
                pending.swap(inputs);
            }
            for (std::vector<Input>::const_iterator input = pending.begin();
                 input != pending.end(); ++input) {
                const bool sent = input->type == Input::POINTER
                    ? SendPointerEvent(client, input->x, input->y, input->value)
                    : SendKeyEvent(client,
                                   static_cast<uint32_t>(input->value),
                                   input->down ? TRUE : FALSE);
                if (!sent) {
                    SetConnectionError();
                    return;
                }
            }

            const int ready = WaitForMessage(client, 50000);
            if (!running.load()) break;
            if (ready < 0) {
                SetConnectionError();
                return;
            }
            if (ready > 0) {
                std::lock_guard<std::mutex> lock(mutex);
                if (!HandleRFBServerMessage(client)) {
                    connected = false;
                    running.store(false);
                    return;
                }
            }
        }
    }

    void SetConnectionError() {
        std::lock_guard<std::mutex> lock(mutex);
        connected = false;
        running.store(false);
    }

    rfbClient *client;
    uint8_t *frameBuffer;
    std::atomic<bool> running;
    bool connected;
    std::string passwordValue;
    std::mutex mutex;
    std::thread worker;
    std::vector<Input> inputs;
    std::chrono::steady_clock::time_point lastAccess;
};

std::map<std::string, std::shared_ptr<VncSession> > sessions;
std::mutex sessionsMutex;

void removeExpiredSessions() {
    std::vector<std::shared_ptr<VncSession> > expired;
    const std::chrono::steady_clock::time_point now =
        std::chrono::steady_clock::now();
    {
        std::lock_guard<std::mutex> lock(sessionsMutex);
        for (std::map<std::string, std::shared_ptr<VncSession> >::iterator entry =
                 sessions.begin(); entry != sessions.end();) {
            if (entry->second->IsExpired(now)) {
                expired.push_back(entry->second);
                entry = sessions.erase(entry);
            } else {
                ++entry;
            }
        }
    }
}

std::shared_ptr<VncSession> findSession(const std::string& id) {
    if (!validSessionId(id)) return std::shared_ptr<VncSession>();
    std::lock_guard<std::mutex> lock(sessionsMutex);
    std::map<std::string, std::shared_ptr<VncSession> >::iterator found =
        sessions.find(id);
    if (found == sessions.end()) return std::shared_ptr<VncSession>();
    return found->second;
}

void eraseSession(const std::string& id) {
    std::shared_ptr<VncSession> removed;
    {
        std::lock_guard<std::mutex> lock(sessionsMutex);
        std::map<std::string, std::shared_ptr<VncSession> >::iterator found =
            sessions.find(id);
        if (found != sessions.end()) {
            removed = found->second;
            sessions.erase(found);
        }
    }
}

bool getSessionId(JSONParse *request, std::string& id) {
    return request != NULL && request->GetValueString("session", &id) &&
        validSessionId(id);
}

} // namespace

int MyWebServer::API_VNCConnect(WebRequestBuffer *rqbuffer,
                                WebServerClient *webclient, JSONParse *jp) {
    removeExpiredSessions();
    JSONParse response;
    std::string name;
    if (jp == NULL || !jp->GetValueString("name", &name) || name.empty()) {
        response.AddObject("result", "error");
        addJsonString(response, "message", "Choose a virtual machine.");
        return sendJson(rqbuffer, webclient, response);
    }
    if (!LoadQEMUs()) {
        response.AddObject("result", "error");
        addJsonString(response, "message",
                      "Could not load the virtual machine configuration.");
        return sendJson(rqbuffer, webclient, response);
    }

    QEMU *selected = NULL;
    for (std::list<QEMU>::iterator machine = qemus.begin();
         machine != qemus.end(); ++machine) {
        std::string configuredName;
        machine->getConfig()->GetValueString("name", &configuredName);
        if (configuredName == name) {
            selected = &*machine;
            break;
        }
    }
    std::string display;
    if (selected == NULL || !selected->IsRunning() ||
        !selected->getConfig()->GetValueString("display", &display) ||
        display != "vnc") {
        response.AddObject("result", "error");
        addJsonString(response, "message",
                      "The selected virtual machine is not running with VNC enabled.");
        return sendJson(rqbuffer, webclient, response);
    }

    int port = 5900;
    selected->getConfig()->GetValueInt("vnc_port", &port);
    if (port < 5900 || port > 5999) {
        response.AddObject("result", "error");
        addJsonString(response, "message",
                      "The virtual machine has an invalid VNC port.");
        return sendJson(rqbuffer, webclient, response);
    }

    std::string password;
    std::string passwordId;
    if (selected->getConfig()->GetValueString("vnc_password_id", &passwordId) &&
        !readVncPassword(passwordId, password)) {
        response.AddObject("result", "error");
        addJsonString(response, "message",
                      "Could not read the configured VNC password.");
        return sendJson(rqbuffer, webclient, response);
    }

    {
        std::lock_guard<std::mutex> lock(sessionsMutex);
        if (sessions.size() >= 16) {
            response.AddObject("result", "error");
            addJsonString(response, "message",
                          "The server already has the maximum number of VNC sessions.");
            return sendJson(rqbuffer, webclient, response);
        }
    }

    std::shared_ptr<VncSession> session(new VncSession());
    if (!session->Connect(port, password)) {
        response.AddObject("result", "error");
        addJsonString(response, "message",
                      "Could not connect to the VM's VNC server. Verify that the VM is running.");
        return sendJson(rqbuffer, webclient, response);
    }

    std::string id;
    if (!createSessionId(id)) {
        response.AddObject("result", "error");
        addJsonString(response, "message",
                      "Could not create a secure VNC session.");
        return sendJson(rqbuffer, webclient, response);
    }
    {
        std::lock_guard<std::mutex> lock(sessionsMutex);
        if (sessions.size() >= 16 || sessions.find(id) != sessions.end()) {
            response.AddObject("result", "error");
            addJsonString(response, "message",
                          "The server cannot accept another VNC session.");
            return sendJson(rqbuffer, webclient, response);
        }
        sessions[id] = session;
    }

    response.AddObject("result", "success");
    addJsonString(response, "session", id);
    addJsonString(response, "name", name);
    return sendJson(rqbuffer, webclient, response);
}

int MyWebServer::API_VNCFrame(WebRequestBuffer *rqbuffer,
                              WebServerClient *webclient, JSONParse *jp) {
    removeExpiredSessions();
    JSONParse response;
    std::string id;
    std::shared_ptr<VncSession> session;
    if (getSessionId(jp, id)) session = findSession(id);
    if (!session) {
        response.AddObject("result", "error");
        addJsonString(response, "message", "The VNC session was not found.");
        return sendJson(rqbuffer, webclient, response);
    }
    session->Touch();

    std::vector<unsigned char> pngBytes;
    int width = 0;
    int height = 0;
    std::string error;
    if (!session->GetPng(pngBytes, width, height, error)) {
        eraseSession(id);
        response.AddObject("result", "error");
        addJsonString(response, "message", error);
        return sendJson(rqbuffer, webclient, response);
    }
    response.AddObject("result", "success");
    response.AddObject("width", width);
    response.AddObject("height", height);
    addJsonString(response, "image", base64Encode(pngBytes));
    return sendJson(rqbuffer, webclient, response);
}

int MyWebServer::API_VNCInput(WebRequestBuffer *rqbuffer,
                              WebServerClient *webclient, JSONParse *jp) {
    removeExpiredSessions();
    JSONParse response;
    std::string id;
    std::string type;
    std::shared_ptr<VncSession> session;
    if (getSessionId(jp, id)) session = findSession(id);
    bool accepted = false;
    if (session && jp->GetValueString("type", &type)) {
        session->Touch();
        if (type == "pointer") {
            int x = 0;
            int y = 0;
            int buttonMask = 0;
            accepted = jp->GetValueInt("x", &x) &&
                jp->GetValueInt("y", &y) &&
                jp->GetValueInt("buttonMask", &buttonMask) &&
                session->QueuePointer(x, y, buttonMask);
        } else if (type == "key") {
            int key = 0;
            int down = 0;
            accepted = jp->GetValueInt("key", &key) &&
                jp->GetValueInt("down", &down) &&
                (down == 0 || down == 1) && key > 0 &&
                session->QueueKey(static_cast<uint32_t>(key), down != 0);
        }
    }
    response.AddObject("result", accepted ? "success" : "error");
    if (!accepted) {
        addJsonString(response, "message",
                      "The VNC input event was invalid or the session ended.");
    }
    return sendJson(rqbuffer, webclient, response);
}

int MyWebServer::API_VNCDisconnect(WebRequestBuffer *rqbuffer,
                                   WebServerClient *webclient, JSONParse *jp) {
    removeExpiredSessions();
    JSONParse response;
    std::string id;
    if (!getSessionId(jp, id)) {
        response.AddObject("result", "error");
        addJsonString(response, "message", "The VNC session ID is invalid.");
        return sendJson(rqbuffer, webclient, response);
    }

    eraseSession(id);
    response.AddObject("result", "success");
    return sendJson(rqbuffer, webclient, response);
}