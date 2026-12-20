#ifndef _BUFFER_H_
#define _BUFFER_H_

#include <cstddef>

class Buffer {
public:
    Buffer(size_t size);
    Buffer(const Buffer& other);
    ~Buffer();

    Buffer& operator=(const Buffer& other);

    bool resize(size_t newSize);

    char* getData() { return data; };
    char* getData(size_t offset) { return data + offset; };
    char *getWriteBuffer (size_t offset, size_t length);
    size_t removeFront(size_t length);
    size_t getSize() { return size; };
private:
    char* data;
    size_t size;
    size_t allocatedSize;
};

#endif // _BUFFER_H_