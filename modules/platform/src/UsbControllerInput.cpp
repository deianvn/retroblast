#include "retroblast/platform/TvPlatform.hpp"

#include <charconv>
#include <cmath>
#include <stdexcept>
#include <locale>
#include <sstream>

#ifdef __ANDROID__
#include <kit2d/platform/android/Activity.hpp>
#include <cerrno>
#include <linux/usbdevice_fs.h>
#include <sys/ioctl.h>
#endif

namespace retroblast::platform {
namespace {
template<typename Number>
Number parseNumber(const std::string& text) {
    Number value {};
    const auto parsed = std::from_chars(text.data(), text.data() + text.size(), value);
    if (parsed.ec != std::errc{} || parsed.ptr != text.data() + text.size())
        throw std::invalid_argument("Invalid USB controller event number");
    return value;
}

#ifdef __ANDROID__
struct UsbActivity {
    JNIEnv* env {kit2d::android::environment()};
    jobject activity {};
    jclass type {};

    void check() const {
        if (!env->ExceptionCheck()) return;
        env->ExceptionDescribe();
        env->ExceptionClear();
        throw kit2d::Err("Android USB controller bridge failed");
    }

    UsbActivity() {
        if (!env || env->PushLocalFrame(16) < 0) throw kit2d::Err("Cannot access Android USB controllers");
        activity = kit2d::android::activity();
        if (!activity) { env->PopLocalFrame(nullptr); throw kit2d::Err("Android USB activity is unavailable"); }
        type = env->GetObjectClass(activity);
        check();
    }
    ~UsbActivity() { env->PopLocalFrame(nullptr); }

    std::vector<std::string> strings(const char* method) const {
        const auto id = env->GetMethodID(type, method, "()[Ljava/lang/String;");
        check();
        const auto array = static_cast<jobjectArray>(env->CallObjectMethod(activity, id));
        check();
        if (!array) throw kit2d::Err("Android USB bridge returned no array");
        std::vector<std::string> result;
        const auto count = env->GetArrayLength(array);
        for (jsize i = 0; i < count; ++i) {
            const auto element = static_cast<jstring>(env->GetObjectArrayElement(array, i));
            check();
            if (!element) throw kit2d::Err("Android USB bridge returned an empty string reference");
            const auto* text = env->GetStringUTFChars(element, nullptr);
            check();
            if (!text) throw kit2d::Err("Cannot read Android USB controller event");
            result.emplace_back(text);
            env->ReleaseStringUTFChars(element, text);
            env->DeleteLocalRef(element);
        }
        return result;
    }
};
#endif
}

bool TvPlatform::supportsExclusiveUsbControllers() noexcept {
#ifdef __ANDROID__
    return true;
#else
    return false;
#endif
}

std::vector<UsbControllerDevice> TvPlatform::usbControllerDevices() const {
    std::vector<UsbControllerDevice> devices;
#ifdef __ANDROID__
    const auto rows = UsbActivity{}.strings("usbControllerDevices");
    if (rows.size() % 4) throw kit2d::Err("Invalid Android USB controller list");
    for (std::size_t i = 0; i < rows.size(); i += 4)
        devices.push_back({rows[i], rows[i + 1], rows[i + 2], rows[i + 3] == "1"});
#endif
    return devices;
}

void TvPlatform::toggleUsbController(const std::string& path) {
#ifdef __ANDROID__
    UsbActivity bridge;
    const auto id = bridge.env->GetMethodID(bridge.type, "toggleUsbController", "(Ljava/lang/String;)V");
    bridge.check();
    const auto name = bridge.env->NewStringUTF(path.c_str());
    bridge.check();
    bridge.env->CallVoidMethod(bridge.activity, id, name);
    bridge.check();
#else
    (void)path;
    throw std::logic_error("Exclusive USB controllers require Android");
#endif
}

void TvPlatform::pollUsbControllers(input::DeviceRegistry& registry, PlatformFrameEvents& events) {
#ifdef __ANDROID__
    const auto pending = UsbActivity{}.strings("consumeUsbControllerEvents");
    if (pending.size() % 6) throw kit2d::Err("Invalid Android USB controller events");
    for (std::size_t i = 0; i < pending.size(); i += 6)
        handleUsbControllerEvent({pending.begin() + i, pending.begin() + i + 6}, registry, events);
#else
    (void)registry;
    (void)events;
#endif
}

void TvPlatform::handleUsbControllerEvent(const std::vector<std::string>& event,
    input::DeviceRegistry& registry, PlatformFrameEvents& events) {
    if (event.size() != 6) throw std::invalid_argument("Invalid USB controller event size");
    const auto& kind = event[0];
    if (kind == "notice") {
        events.inputNotices.push_back(event[2]);
        return;
    }
    const auto device = parseNumber<input::DeviceRuntimeId>(event[1]);
    if (device > -1000000) throw std::invalid_argument("Invalid USB controller device identity");
    if (kind == "connect") {
        input::DeviceIdentity identity;
        identity.runtimeId = device;
        identity.kind = input::ControllerKind::Gamepad;
        identity.controllerTypeKey = "generic_gamepad";
        identity.individualDeviceKey = event[3];
        identity.baseName = event[2];
        identity.vendorId = parseNumber<std::uint16_t>(event[4]);
        identity.productId = parseNumber<std::uint16_t>(event[5]);
        if (!identity.individualDeviceKey.starts_with("rawjoy:usb-hid:"))
            throw std::invalid_argument("Invalid persistent USB controller identity");
        events.connectedDevices.push_back(registry.registerDevice(std::move(identity)));
        return;
    }
    if (kind == "disconnect") {
        registry.unregisterDevice(device);
        axisHighState_.erase(device);
        lastHatState_.erase(device);
        std::erase_if(events.connectedDevices, [&](const auto& identity) { return identity.runtimeId == device; });
        std::erase_if(events.wizardEvents, [&](const auto& capture) { return capture.sourceDeviceId == device; });
        std::erase_if(events.uiEvents, [&](const auto& command) { return command.sourceDeviceId == device; });
        events.disconnectedDevices.push_back(device);
        return;
    }
    if (!registry.isConnected(device)) throw std::invalid_argument("USB input received before device connection");
    const auto index = parseNumber<unsigned>(event[2]);
    float value {};
    std::istringstream number(event[3]);
    number.imbue(std::locale::classic());
    number >> std::noskipws >> value;
    if (!number || !number.eof()) throw std::invalid_argument("Invalid USB controller input number");
    if (!std::isfinite(value)) throw std::invalid_argument("Non-finite USB controller input");
    if (kind == "button" && index < 256 && (value == 0 || value == 1)) {
        routeRawButton(device, static_cast<std::uint8_t>(index), value != 0, false, registry, events);
    } else if (kind == "axis" && index < static_cast<unsigned>(input::PhysicalAxis::Count) && value >= -1 && value <= 1) {
        routeAxis(device, static_cast<input::PhysicalAxis>(index), value, true, registry, events);
    } else if (kind == "dpad" && index < 4 && (value == 0 || value == 1)) {
        constexpr input::PhysicalButton buttons[] {input::PhysicalButton::DPadUp, input::PhysicalButton::DPadDown,
            input::PhysicalButton::DPadLeft, input::PhysicalButton::DPadRight};
        routeButton(device, buttons[index], value != 0, registry, events);
    } else {
        throw std::invalid_argument("Invalid USB controller input type or value");
    }
}
}

#ifdef __ANDROID__
extern "C" JNIEXPORT jint JNICALL
Java_com_retroblast_tv_RetroBlastTvActivity_reconnectUsbKernelDriver(JNIEnv*, jclass, jint descriptor, jint interfaceId) {
    usbdevfs_ioctl request {};
    request.ifno = interfaceId;
    request.ioctl_code = USBDEVFS_CONNECT;
    return ioctl(descriptor, USBDEVFS_IOCTL, &request) == 0 ? 0 : errno;
}
#endif
