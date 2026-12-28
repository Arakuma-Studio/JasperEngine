// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

namespace jasperengine::editor{

    // Owns a class's private part, a type its header only declares. Unlike std::unique_ptr: a const
    // owner sees it const, and the pointer still reads while the part is destroyed (libc++ nulls its
    // own first), as fields of the owner would.
    template<typename T>
    class ImplPtr{
    private:
        T* part;

    public:
        explicit ImplPtr(T* part): part(part) {}
        ~ImplPtr() { delete part; }
        ImplPtr(const ImplPtr&) = delete;
        ImplPtr& operator=(const ImplPtr&) = delete;

        T* operator->() { return part; }
        const T* operator->() const { return part; }
    };

    // The same private part, not owned: for the classes that hold Project's methods by topic
    template<typename T>
    class ImplRef{
    private:
        T& part;

    public:
        explicit ImplRef(T& part): part(part) {}
        ImplRef(const ImplRef&) = delete;
        ImplRef& operator=(const ImplRef&) = delete;

        T* operator->() { return &part; }
        const T* operator->() const { return &part; }
    };

}
