#pragma once
#include <algorithm>
#include <cstddef>
#include <exception>
#include <execution>
#include <numeric>
#include <vector>

namespace e999
{
    // Runs body(begin, end, chunkIndex) over [0, count) in chunks on the system thread pool
    // (A-6). Small ranges run inline. Exceptions are caught per chunk and the first one is
    // rethrown on the calling thread; parallel algorithms would otherwise call terminate.
    template<class Body> std::size_t ParallelChunks(std::size_t count, std::size_t chunk, Body&& body)
    {
        const std::size_t chunks = chunk ? (count + chunk - 1) / chunk : 0;
        if (chunks <= 1) { if (count) body(std::size_t(0), count, std::size_t(0)); return chunks; }
        std::vector<std::size_t> ids(chunks);std::iota(ids.begin(), ids.end(), std::size_t(0));
        std::vector<std::exception_ptr> errors(chunks);
        std::for_each(std::execution::par, ids.begin(), ids.end(), [&](std::size_t id) {
            try { body(id * chunk, (std::min)(count, (id + 1) * chunk), id); } catch (...) { errors[id] = std::current_exception(); } });
        for (auto& error : errors) if (error) std::rethrow_exception(error);
        return chunks;
    }
}
