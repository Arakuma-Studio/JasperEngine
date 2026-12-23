// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "RetiredPreviews.h"

#include "render/SystemRender.h"

#include <algorithm>

using namespace jasperengine;

editor::RetiredPreviews::RetiredPreviews(Complete isComplete):
    complete(isComplete ? std::move(isComplete) : Complete(SystemRender::isUploadTokenComplete)){
}

editor::RetiredPreviews::~RetiredPreviews() = default;

void editor::RetiredPreviews::retire(std::shared_ptr<void> owner, uint64_t token){
    if (!owner || complete(token))
        return;
    retired.push_back({std::move(owner), token});
}

void editor::RetiredPreviews::release(){
    if (retired.empty())
        return;
    retired.erase(std::remove_if(retired.begin(), retired.end(),
                                 [this](const Retired& r) { return complete(r.token); }),
                  retired.end());
}

size_t editor::RetiredPreviews::size() const{
    return retired.size();
}
