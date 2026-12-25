#include "retroblast/platform/TvPlatform.hpp"
#include "retroblast/input/RemoteController.hpp"

#ifdef __ANDROID__
#include <kit2d/platform/android/Activity.hpp>
#endif

namespace retroblast::platform {

#ifdef __ANDROID__
namespace {
void checkRemoteInputException(JNIEnv& env) {
    if (!env.ExceptionCheck()) return;
    env.ExceptionDescribe();
    env.ExceptionClear();
    throw kit2d::Err("Android remote input failed");
}

struct RemoteActivityFrame {
    JNIEnv& env;
    explicit RemoteActivityFrame(JNIEnv& environment) : env(environment) {
        if (env.PushLocalFrame(8) < 0) throw kit2d::Err("Cannot access Android remote input");
    }
    ~RemoteActivityFrame() { env.PopLocalFrame(nullptr); }
};
}
#endif

bool TvPlatform::isAndroidKeyRemote(const kit2d::ControllerInfo& info) {
#ifdef __ANDROID__
    auto* env = kit2d::android::environment();
    if (!env) throw kit2d::Err("Cannot access Android remote input");
    RemoteActivityFrame frame {*env};
    const auto activity = kit2d::android::activity();
    if (!activity) throw kit2d::Err("Android remote activity is unavailable");
    const auto type = env->GetObjectClass(activity);
    checkRemoteInputException(*env);
    const auto classify = env->GetMethodID(type, "isKeyRemoteDevice", "(Ljava/lang/String;II)Z");
    checkRemoteInputException(*env);
    const auto name = env->NewStringUTF(info.name.c_str());
    checkRemoteInputException(*env);
    const bool remote = env->CallBooleanMethod(activity, classify, name,
        static_cast<jint>(info.vendor), static_cast<jint>(info.product)) == JNI_TRUE;
    checkRemoteInputException(*env);
    return remote;
#else
    (void)info;
    return false;
#endif
}

UiCommand TvPlatform::remoteNavigationCommand(std::uint8_t key) const {
    UiCommand fallback = UiCommand::None;
    switch (static_cast<input::RemoteKey>(key)) {
    case input::RemoteKey::Up: fallback = UiCommand::Up; break;
    case input::RemoteKey::Down: fallback = UiCommand::Down; break;
    case input::RemoteKey::Left: fallback = UiCommand::Left; break;
    case input::RemoteKey::Right: fallback = UiCommand::Right; break;
    case input::RemoteKey::Select: case input::RemoteKey::Enter:
    case input::RemoteKey::NumpadEnter: case input::RemoteKey::Space: fallback = UiCommand::Select; break;
    case input::RemoteKey::Back: case input::RemoteKey::Escape: fallback = UiCommand::Back; break;
    case input::RemoteKey::Menu: fallback = UiCommand::Menu; break;
    default: break;
    }
    return navigationControlCommand(input::kTvRemoteController,
        input::PhysicalControl::fromRawButton(key), fallback);
}

void TvPlatform::handleRemoteKey(std::uint8_t key, bool pressed, PlatformFrameEvents& events) {
    const auto control = input::PhysicalControl::fromRawButton(key);
    auto& held = remoteNavigationState_.buttons[static_cast<std::size_t>(control.button)];
    if (held == pressed) return;
    held = pressed;
    remoteNavigationState_.connected = true;
    events.wizardEvents.push_back({input::kTvRemoteController, control, pressed, pressed ? 1.0f : 0.0f});
    if (pressed) {
        const auto command = remoteNavigationCommand(key);
        if (command != UiCommand::None)
            events.uiEvents.push_back({command, input::kTvRemoteController, true});
    }
}

void TvPlatform::pollRemoteKeys(PlatformFrameEvents& events) {
#ifdef __ANDROID__
    auto* env = kit2d::android::environment();
    if (!env) throw kit2d::Err("Cannot access Android remote input");
    RemoteActivityFrame frame {*env};
    const auto check = [&]() { checkRemoteInputException(*env); };
    const auto activity = kit2d::android::activity();
    if (!activity) throw kit2d::Err("Android remote activity is unavailable");
    const auto type = env->GetObjectClass(activity);
    check();
    if (!type) throw kit2d::Err("Android remote activity class is unavailable");
    const auto enable = env->GetMethodID(type, "setCustomRemoteInput", "(Z)V");
    check();
    const auto consume = env->GetMethodID(type, "consumeRemoteKeys", "()[J");
    check();
    if (!enable || !consume) throw kit2d::Err("Android remote input methods are unavailable");
    if (!sentRemoteNavigationEnabled_ || *sentRemoteNavigationEnabled_ != remoteNavigationEnabled_) {
        env->CallVoidMethod(activity, enable, remoteNavigationEnabled_ ? JNI_TRUE : JNI_FALSE);
        check();
        sentRemoteNavigationEnabled_ = remoteNavigationEnabled_;
    }
    const auto array = static_cast<jlongArray>(env->CallObjectMethod(activity, consume));
    check();
    if (!array) throw kit2d::Err("Android remote input returned no event array");
    const auto count = env->GetArrayLength(array);
    std::vector<jlong> keys(static_cast<std::size_t>(count));
    if (count) env->GetLongArrayRegion(array, 0, count, keys.data());
    check();
    for (const auto key : keys) {
        if (key < 0 || (key >> 1) > 255) throw kit2d::Err("Invalid Android remote key");
        handleRemoteKey(static_cast<std::uint8_t>(key >> 1), (key & 1) != 0, events);
    }
#else
    (void)events;
#endif
}

} // namespace retroblast::platform
