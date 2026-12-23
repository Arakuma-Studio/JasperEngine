// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

namespace jasperengine::editor{

    // Preview scenes a worker loaded in an async-thread scope: the uploads it queued read their
    // pixels and vertices until the render queue runs them. Each goes once the queue ran past the
    // token taken after the scope committed them: on a later frame (release()), never by waiting,
    // and what is left goes with this.
    class RetiredPreviews{
    public:
        using Complete = std::function<bool(uint64_t token)>;

        // complete: SystemRender::isUploadTokenComplete unless a test gives its own
        explicit RetiredPreviews(Complete isComplete = nullptr);
        ~RetiredPreviews();

        RetiredPreviews(const RetiredPreviews&) = delete;
        RetiredPreviews& operator=(const RetiredPreviews&) = delete;

        // freed now when the queue already ran past token
        void retire(std::shared_ptr<void> owner, uint64_t token);
        // frees the ones whose token the queue ran past
        void release();
        size_t size() const;

    private:
        struct Retired{
            std::shared_ptr<void> owner;
            uint64_t token = 0;
        };
        Complete complete;
        std::vector<Retired> retired;
    };

}
