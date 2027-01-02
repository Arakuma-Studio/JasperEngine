// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "TestSystem.h"

#include "Input.h"
#include "TestPaths.h"
#include "log/LogSinks.h"

#if defined(SOKOL_VULKAN) && defined(JASPER_TEST_HAS_GPU)
#include "VulkanContext.h"
#elif defined(SOKOL_METAL) && defined(JASPER_TEST_HAS_GPU)
#include "HeadlessContext.h"
#endif

#include <cstdarg>
#include <cstdio>
#include <filesystem>
#include <map>
#include <memory>

using namespace jasperengine;

namespace jasperengine::test {

TestSystem::TestSystem(){
    std::error_code error;
    std::filesystem::create_directories(getUserDataPath(), error);
    std::filesystem::create_directories(getShaderPath(), error);
}

TestSystem& TestSystem::get(){
    return static_cast<TestSystem&>(System::instance());
}

TestSystem::FrenchKeyboard::FrenchKeyboard(){
    get().keyLabel = [](int key) -> std::string {
        static const std::map<int, std::string> differs = {
            {D_KEY_Q, "a"}, {D_KEY_A, "q"}, {D_KEY_W, "z"}, {D_KEY_Z, "w"}, {D_KEY_SEMICOLON, "m"}, {D_KEY_M, ","},
            {D_KEY_COMMA, ";"}, {D_KEY_2, "\xC3\xA9"}, {D_KEY_LEFT_BRACKET, ""},
        };
        const auto found = differs.find(key);
        if (found != differs.end()) return found->second;
        return key >= D_KEY_A && key <= D_KEY_Z ? std::string(1, static_cast<char>(key - D_KEY_A + 'a')) : std::string();
    };
}

TestSystem::FrenchKeyboard::~FrenchKeyboard(){
    get().keyLabel = nullptr;
}

std::mutex& TestSystem::instanceMutex(){
    // never destroyed: the log thread may forward a line during exit
    static std::mutex* mutex = new std::mutex();
    return *mutex;
}

void TestSystem::setScreenSize(int width, int height){
    screenWidth = width;
    screenHeight = height;
}

int TestSystem::getScreenWidth(){
    return screenWidth;
}

int TestSystem::getScreenHeight(){
    return screenHeight;
}

sg_swapchain TestSystem::getSokolSwapchain(){
#if defined(SOKOL_VULKAN) && defined(JASPER_TEST_HAS_GPU)
    sg_swapchain swapchain = VulkanContext::swapchain();
#else
    sg_swapchain swapchain = System::getSokolSwapchain();
    swapchain.gl.framebuffer = windowFramebuffer;
#endif
    if (swapchainInvalid)
        swapchain.invalid = true;
    return swapchain;
}

}  // namespace jasperengine::test

#if defined(SOKOL_VULKAN) && defined(JASPER_TEST_HAS_GPU)

namespace jasperengine::test {

sg_environment TestSystem::getSokolEnvironment(){
    return VulkanContext::environment();
}

}  // namespace jasperengine::test
#elif defined(SOKOL_METAL) && defined(JASPER_TEST_HAS_GPU)

namespace jasperengine::test {

sg_environment TestSystem::getSokolEnvironment(){
    sg_environment env = System::getSokolEnvironment();
    env.metal.device = HeadlessContext::getMetalDevice();
    return env;
}

}  // namespace jasperengine::test
#endif

namespace jasperengine::test {

std::optional<std::string> TestSystem::providedPath(std::function<std::string()> PathProvider::* path){
    std::function<std::string()> provided;
    {
        std::lock_guard<std::mutex> lock(pathProviderMutex);
        provided = pathProvider.*path;
        if (!provided) return std::nullopt;
        pathProviderCalls++;
    }
    struct CallEnd {
        TestSystem& system;
        ~CallEnd(){
            std::lock_guard<std::mutex> lock(system.pathProviderMutex);
            if (--system.pathProviderCalls == 0) system.pathProviderIdle.notify_all();
        }
    } callEnd{*this};
    return provided();
}

std::string TestSystem::getAssetPath(){
    if (const auto path = providedPath(&PathProvider::assets))
        return *path;
    if (!assetPathOverride.empty())
        return assetPathOverride;
    return testPaths().assetDir;
}

void TestSystem::setAssetPath(const std::string& path){
    assetPathOverride = path;
}

std::string TestSystem::getCrashReportPath(){
    return std::string();
}

std::string TestSystem::getUserDataPath(){
    if (const auto path = providedPath(&PathProvider::userData))
        return *path;
    if (!userDataPathOverride.empty())
        return userDataPathOverride;
    return testPaths().binaryDir + "/userdata";
}

void TestSystem::setUserDataPath(const std::string& path){
    userDataPathOverride = path;
}

void TestSystem::setPathProvider(PathProvider provider){
    std::unique_lock<std::mutex> lock(pathProviderMutex);
    pathProvider = std::move(provider);
    pathProviderIdle.wait(lock, [this](){ return pathProviderCalls == 0; });
}

void TestSystem::clearPathProvider(){
    setPathProvider(PathProvider());
}

bool TestSystem::syncFileSystem(){
    fileSystemSyncs++;
    return true;
}

bool TestSystem::platformOpenURL(const std::string& url){
    openedUrls.push_back(url);
    return true;
}

std::string TestSystem::getCachePath(){
    return getUserDataPath();
}

std::string TestSystem::getLuaPath(){
    if (const auto path = providedPath(&PathProvider::lua))
        return *path;
    return getAssetPath();
}

std::string TestSystem::getShaderPath(){
    return testPaths().binaryDir + "/shaders";
}

bool TestSystem::isUserDataLoaded(){
    return true;
}

void TestSystem::installLogSinks(){
    // every line is recorded, Log::verbose (Trace) included, as before the logger had levels
    Logger::setDefaultLevel(LogLevel::Trace);
    Logger::addSink(std::make_unique<PlatformSink>(*this));
}

void TestSystem::platformLog(const int type, const char* fmt, va_list args){
    va_list copy;
    va_copy(copy, args);
    char buffer[2048];
    std::vsnprintf(buffer, sizeof(buffer), fmt, copy);
    va_end(copy);

    {
        std::lock_guard<std::mutex> lock(logMutex);
        logs.push_back({type, buffer});
    }

    // A test that swaps another System in (SystemTestAccess::swap) to read the log gets the
    // line too, as when Log:: called System::instance().platformLog directly: the sink is
    // bound to this TestSystem. A swapped System deriving from TestSystem comes back here,
    // which the guard stops.
    static thread_local bool forwarding = false;
    if (!forwarding) {
        std::lock_guard<std::mutex> lock(instanceMutex());
        if (System::hasInstance()) {
            System& current = System::instance();
            if (&current != this) {
                forwarding = true;
                va_list forwarded;
                va_copy(forwarded, args);
                current.platformLog(type, fmt, forwarded);
                va_end(forwarded);
                forwarding = false;
                return;
            }
        }
    }

    System::platformLog(type, fmt, args);
}

std::vector<TestSystem::LogEntry> TestSystem::getLogs() const{
    Logger::flush();
    std::lock_guard<std::mutex> lock(logMutex);
    return logs;
}

size_t TestSystem::countLogs(int type, const std::string& text) const{
    Logger::flush();
    std::lock_guard<std::mutex> lock(logMutex);
    size_t count = 0;
    for (const LogEntry& entry : logs){
        if (entry.type == type && (text.empty() || entry.message.find(text) != std::string::npos))
            count++;
    }
    return count;
}

void TestSystem::clearLogs(){
    Logger::flush();
    std::lock_guard<std::mutex> lock(logMutex);
    clearedLogs += logs.size();
    logs.clear();
}

size_t TestSystem::getLogSequence() const{
    Logger::flush();
    std::lock_guard<std::mutex> lock(logMutex);
    return clearedLogs + logs.size();
}

std::vector<TestSystem::LogEntry> TestSystem::getLogsSince(size_t sequence) const{
    Logger::flush();
    std::lock_guard<std::mutex> lock(logMutex);
    const size_t first = sequence > clearedLogs ? sequence - clearedLogs : 0;
    if (first >= logs.size())
        return {};
    return std::vector<LogEntry>(logs.begin() + first, logs.end());
}

void TestSystem::showVirtualKeyboard(std::wstring text){
    virtualKeyboardShows++;
    virtualKeyboardText = text;
    virtualKeyboardTraits = TextEntryTraits();
}

void TestSystem::showVirtualKeyboard(const std::wstring& text, const TextEntryTraits& traits){
    virtualKeyboardShows++;
    virtualKeyboardText = text;
    virtualKeyboardTraits = traits;
}

void TestSystem::updateVirtualKeyboardText(const std::wstring& text, int selectionStart, int selectionEnd){
    virtualKeyboardUpdates++;
    virtualKeyboardUpdateText = text;
    virtualKeyboardSelection[0] = selectionStart;
    virtualKeyboardSelection[1] = selectionEnd;
}

void TestSystem::hideVirtualKeyboard(){
    virtualKeyboardHides++;
}

void TestSystem::setTextInputArea(float x, float y, float width, float height){
    textInputArea[0] = x;
    textInputArea[1] = y;
    textInputArea[2] = width;
    textInputArea[3] = height;
    textInputAreaCalls++;
}

void TestSystem::setMouseCursor(CursorType type){
    mouseCursor = type;
}

}  // namespace jasperengine::test
