
#include <stdlib.h>
#include <string.h>
#include <new>

#include "buffer.h"

#define BUFFER_CHUNK_SIZE 8192

Buffer::Buffer(size_t size) : data(nullptr), size(0), allocatedSize(0) {
    resize(size);
}

Buffer::Buffer(const Buffer& other) : data(nullptr), size(0), allocatedSize(0) {
    *this = other;
}

Buffer::~Buffer() {
    free(data);
    data = nullptr;
    size = 0;
    allocatedSize = 0;
}

Buffer& Buffer::operator=(const Buffer& other) {
    if (this == &other) return *this;

    char* newData = nullptr;
    if (other.size > 0) {
        newData = static_cast<char*>(malloc(other.size));
        if (!newData) throw std::bad_alloc();
        memcpy(newData, other.data, other.size);
    }

    free(data);
    data = newData;
    size = other.size;
    allocatedSize = other.size;
    return *this;
}

bool Buffer::resize(size_t newSize) {
    if (newSize == 0) {
        free(data);
        data = nullptr;
        size = 0;
        allocatedSize = 0;
        return true;
    }

    if (newSize == size) return true;
    if (newSize > allocatedSize) {
        const size_t newAllocatedSize =
            (newSize / BUFFER_CHUNK_SIZE + 1) * BUFFER_CHUNK_SIZE;
        char* newData = static_cast<char*>(realloc(data, newAllocatedSize));
        if (!newData) return false;
        data = newData;
        allocatedSize = newAllocatedSize;
    }
    size = newSize;
    return true;
};


char *Buffer::getWriteBuffer (size_t offset, size_t length) {
    if (offset + length > size) {
        if (!resize(offset + length)) return nullptr;
    }
    return data + offset;
};


size_t Buffer::removeFront(size_t length) {
    if (length >= size) {
        size = 0;
        return 0;
    }
    memmove(data, data + length, size - length);
    size -= length;
    return size;
};
