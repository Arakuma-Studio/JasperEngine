// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#ifndef NativeEngine_H_
#define NativeEngine_H_

#include <EGL/egl.h>
#include <GLES3/gl3.h>
#include <jni.h>
#include <android/asset_manager.h>
#include <game-activity/GameActivity.h>
#include <string>
#include "util/FrameLimiter.h"
#include "input/TextEntry.h"
#include "AndroidTextInput.h"
#include "MouseButtons.h"
#include "ProjectStart.h"

struct NativeEngineSavedState {
    bool mHasFocus;
};

struct JniData{
    jobject gameActivityObjRef;
    jclass gameActivityClsRef;

    jmethodID getUserSettingsRef;

    jobject userSettingsObjRef;
    jclass userSettingsClsRef;

    jmethodID getTextForKeyRef;

    jmethodID setBoolForKeyRef;
    jmethodID setIntegerForKeyRef;
    jmethodID setLongForKeyRef;
    jmethodID setFloatForKeyRef;
    jmethodID setDoubleForKeyRef;
    jmethodID setStringForKeyRef;

    jmethodID removeKeyRef;
    jmethodID hasKeyRef;
    jmethodID removeAllKeysRef;
    jmethodID saveUserSettingsRef;

    // null when the activity does not provide them (the System base clipboard is used)
    jmethodID setClipboardText;
    jmethodID getClipboardText;

    // JasperPlatform's static helpers (platform services); null when the class is missing
    jclass platformClsRef;
    jmethodID platformOpenURL;
    jmethodID platformGetPreferredLocales;
    jmethodID platformGetRegion;
    jmethodID platformGetAppVersion;
    jmethodID platformGetAppBuild;
    jmethodID platformGetAppIdentifier;
    jmethodID platformGetAppName;
    jmethodID platformGetOsRelease;
    jmethodID platformGetApiLevel;
    jmethodID platformGetBuildDisplay;
    jmethodID platformGetBuildIncremental;
    jmethodID platformGetDeviceModel;
    jmethodID platformGetSystemMemorySize;
    jmethodID platformGetInternetReachability;
    jmethodID platformVibrate;
    jmethodID platformHapticFeedback;
    jmethodID platformGetScreenDpi;
    jmethodID platformGetRefreshRate;
    jmethodID platformGetRefreshRates;
    jmethodID platformSetPreferredRefreshRate;
    jmethodID platformIsNaturalPortrait;
    jmethodID platformSetOrientationPolicy;
    // the volatile fields its listeners keep (display rotation, device orientation degrees)
    jfieldID platformDisplayRotation;
    jfieldID platformDeviceDegrees;
    // Screen.safeArea: where the game's view lies in the window and the cutout rectangles
    jfieldID platformSafeAreaRevision;
    jfieldID platformSafeAreaInfo;
    jfieldID platformKeyboardHeight;
    // Device's thermal state and memory warnings (spec S56): the listener's state, the onTrimMemory
    // count, and the 2 s poll of the status and the headroom forecast
    jfieldID platformThermalState;
    jfieldID platformTrimMemoryCount;
    jfieldID platformRefreshRate;
    jmethodID platformGetThermalState;
    // MouseMode.CAPTURED: Android's pointer capture
    jmethodID platformSetMouseMode;
    jfieldID platformPointerCaptured;
    // Audio With Other Apps: what is left of the audio focus
    jmethodID platformRequestAudioFocus;
    jfieldID platformAudioFocus;
};

class NativeEngine {
private:
    struct android_app *mApp;
    bool mHasFocus, mIsVisible, mHasWindow;
    bool mHasGLObjects;

    EGLDisplay mEglDisplay;
    EGLSurface mEglSurface;
    // makeContextCurrent's surface while there is no window (GL objects released then)
    EGLSurface mEglReleaseSurface;
    EGLContext mEglContext;
    EGLConfig mEglConfig;

    int mSurfWidth, mSurfHeight;
    // prepareToRender made the surface or loaded the view: doFrame reports the view once, as for a
    // new size (Engine::systemViewChanged raises onCanvasChanged on every call, so not every frame)
    bool mViewChangePending;
    std::string mInternalDataPath;

    // Display.getRotation() in degrees as last read, and whether rotation 0 is portrait
    int mDisplayRotation;
    bool mNaturalPortrait;

    // the last thermal poll (steady clock seconds) and onTrimMemory count the game thread saw
    double mLastThermalPoll = -1.0e9;
    int mTrimMemoryCount = 0;

    // JasperPlatform.refreshRate as last read
    float mRefreshRate = 0.0f;

    // Screen.safeArea (safe-area spec 6.5): MainActivity.isFullscreenGame() (read once; a
    // windowed game includes the system bars), and what the last push was computed from
    bool mFullscreenGame;
    bool mSafeAreaKnown;
    ARect mLastCutoutInsets;
    ARect mLastBarInsets;
    int mLastSafeAreaRevision;
    int mLastSafeAreaWidth;
    int mLastSafeAreaHeight;

    // Engine.targetFrameRate where Swappy is not enabled: the EGL swap interval and a limiter
    // (0: none) after each swap
    int mFallbackSwapInterval;
    double mFallbackLimiterFps;
    int mAppliedSwapInterval;
    jasperengine::FrameLimiter mFrameLimiter;

    JNIEnv *mJniEnv;
    JniData mJniData;

    struct NativeEngineSavedState mState;

    jasperengine::android::ProjectStart mProjectStart;

    bool initDisplay();
    bool initSurface();
    bool initContext();

    void killContext();
    // the context current with the window surface, or without the window (a 1x1 pbuffer, or
    // no surface: EGL_KHR_surfaceless_context) to release GL objects; false when it cannot be
    bool makeContextCurrent();
    void killSurface();
    void killDisplay();

    void killGLObjects();

    void handleGamepadMotion(GameActivityMotionEvent* motionEvent);
    // a mouse's or touchpad's event with Engine::isAndroidMouseEvents; false: it stays a finger
    bool handleMouseMotion(const GameActivityMotionEvent* motionEvent);
    // what Java says of the pointer capture (Engine::systemPointerLockChanged)
    void updatePointerCapture(JNIEnv* env);
    jasperengine::android::MouseButtons mMouseButtons;
    jasperengine::android::PointerRequest mPointerRequest;
    // the last position of the pointer in the view; while it is captured the motion adds up here
    float mMouseX = 0.0f, mMouseY = 0.0f;
    // Engine::isAndroidMouseEvents as the current press began: one that began as a finger ends as one
    bool mMouseEvents = false;
    bool mMouseInside = false;
    // the pointer stopped hovering: it left, unless a press comes with it
    bool mMouseLeaving = false;
    bool mPointerCaptured = false;
    // Input's mouse position when the capture's first motion came, given back at its end
    bool mCapturedMotion = false;
    jasperengine::Vector2 mMouseBeforeCapture;
    void handleEglError(EGLint error);

    bool prepareToRender();

    void doFrame();

    bool isAnimating();

    void handleGameActivityInput();
    // the text GameActivity flagged (textInputState): to the document or component field
    void applyTextInputState();

    // the EditorInfo this activity's IME has (a recreated activity starts from its defaults)
    jasperengine::android::ImeEditorInfoCache mImeEditorInfo;

    void setupJNI();
    void setupPlatformJNI(JNIEnv* env);
    // reads JasperPlatform.displayRotation; true when it changed since the last read
    bool refreshDisplayRotation();
    // paces the game again when the screen's refresh rate changed
    void refreshDisplayRate();
    // JasperPlatform's thermal state and onTrimMemory count to Device, once a frame
    void updateDeviceSignals();
    // GameActivity's display cutout insets (and the system bars when windowed), relative to the
    // surface, to Screen when they changed: every frame after the rotation and size checks
    // (cheap; APP_CMD_WINDOW_INSETS_CHANGED, the surface size and JasperPlatform's layout info
    // each arrive on their own schedule)
    void updateSafeArea();

public:
    NativeEngine(struct android_app *app);

    ~NativeEngine();

    static NativeEngine *getInstance();
    JNIEnv* getJniEnv();
    JavaVM* getJavaVM();
    GameActivity* getActivity();
    JniData& getJniData();

    // what to ask of Java for this mode (android::PointerRequest)
    int nextPointerRequest(jasperengine::MouseMode mode);

    void handleCommand(int32_t cmd);
    // what the engine and the project hear of a command, once the project has started
    void handleEngineCommand(int32_t cmd);

    void gameLoop();

    int getSurfWidth();
    int getSurfHeight();
    // the cached Display.getRotation() degrees and the natural orientation of the device
    int getDisplayRotation();
    bool isNaturalPortrait();
    // OrientationEventListener degrees, -1 when unknown or flat
    int getDeviceDegrees();
    // frame pacing without Swappy: applied at the next frame (the context is current there)
    void setFallbackPacing(int swapInterval, double limiterFps);
    void showSoftInput(const std::wstring& text, const jasperengine::TextEntryTraits& traits);
    void hideSoftInput();
    // the field's text replaces the IME's (the field rejected or changed what it typed)
    void setSoftInputText(const std::wstring& text, int selectionStart, int selectionEnd);

    std::string getInternalDataPath();

    AAssetManager* getAssetManager();
};

#endif /* NativeEngine_H_ */
