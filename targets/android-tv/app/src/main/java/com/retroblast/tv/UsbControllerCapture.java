package com.retroblast.tv;

import android.annotation.SuppressLint;
import android.app.Activity;
import android.app.PendingIntent;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.content.SharedPreferences;
import android.hardware.usb.UsbConstants;
import android.hardware.usb.UsbDevice;
import android.hardware.usb.UsbDeviceConnection;
import android.hardware.usb.UsbEndpoint;
import android.hardware.usb.UsbInterface;
import android.hardware.usb.UsbManager;
import android.os.Build;
import android.os.Handler;
import android.os.Looper;
import android.util.Log;
import android.widget.Toast;

import java.util.ArrayDeque;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Comparator;
import java.util.HashMap;
import java.util.HashSet;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.Set;

final class UsbControllerCapture {
    private static final String TAG = "RetroBlastUSB";
    private static final String PERMISSION = "com.retroblast.tv.USB_CONTROLLER_PERMISSION";
    private static final int REPORT_DESCRIPTOR_RETRIES = 5;
    private static final byte[] FALLBACK_081F_E401_DESCRIPTOR = {
            0x05, 0x01, 0x09, 0x04, (byte) 0xa1, 0x01, (byte) 0xa1, 0x02,
            0x75, 0x08, (byte) 0x95, 0x02, 0x15, 0x00, 0x26, (byte) 0xff, 0x00,
            0x35, 0x00, 0x46, (byte) 0xff, 0x00, 0x09, 0x30, 0x09, 0x31, (byte) 0x81, 0x02,
            (byte) 0x95, 0x03, (byte) 0x81, 0x01,
            0x75, 0x01, (byte) 0x95, 0x04, 0x15, 0x00, 0x25, 0x01, 0x35, 0x00, 0x45, 0x01, (byte) 0x81, 0x01,
            0x65, 0x00, 0x75, 0x01, (byte) 0x95, 0x0a, 0x25, 0x01, 0x45, 0x01,
            0x05, 0x09, 0x19, 0x01, 0x29, 0x0a, (byte) 0x81, 0x02,
            0x06, 0x00, (byte) 0xff, 0x75, 0x01, (byte) 0x95, 0x0a, 0x25, 0x01, 0x45, 0x01, 0x09, 0x01, (byte) 0x81, 0x02,
            (byte) 0xc0, (byte) 0xa1, 0x02, 0x75, 0x08, (byte) 0x95, 0x07,
            0x46, (byte) 0xff, 0x00, 0x26, (byte) 0xff, 0x00, 0x09, 0x02, (byte) 0x91, 0x02,
            (byte) 0xc0, (byte) 0xc0
    };
    private final Activity activity;
    private final UsbManager usb;
    private final Handler ui = new Handler(Looper.getMainLooper());
    private final SharedPreferences preferences;
    private final Map<String, Session> sessions = new HashMap<>();
    private final Map<String, String> status = new HashMap<>();
    private final Set<String> attempted = new HashSet<>();
    private final ArrayDeque<String[]> events = new ArrayDeque<>();
    private volatile String[] deviceRows = new String[0];
    private String permissionDevice;
    private boolean resumed, destroyed;

    private final BroadcastReceiver receiver = new BroadcastReceiver() {
        @Override
        @SuppressWarnings("deprecation")
        public void onReceive(Context context, Intent intent) {
            UsbDevice device = intent.getParcelableExtra(UsbManager.EXTRA_DEVICE);
            if (device == null) return;
            String path = device.getDeviceName();
            if (PERMISSION.equals(intent.getAction())) {
                if (!path.equals(permissionDevice)) return;
                permissionDevice = null;
                if (!usb.hasPermission(device)) {
                    status.put(path, "Permission denied; OK to retry");
                    setModelMode(device, "normal");
                    notifyUser("USB controller permission denied. Normal Android input remains available.");
                }
            } else if (UsbManager.ACTION_USB_DEVICE_DETACHED.equals(intent.getAction())) {
                stop(path);
                attempted.remove(path);
                status.remove(path);
                if (path.equals(permissionDevice)) permissionDevice = null;
            }
            discover();
        }
    };

    @SuppressLint("UnspecifiedRegisterReceiverFlag") // Pre-33 receivers are protected by our signature permission instead.
    UsbControllerCapture(Activity activity) {
        this.activity = activity;
        usb = (UsbManager) activity.getSystemService(Context.USB_SERVICE);
        preferences = activity.getSharedPreferences("usb_controller_capture", Context.MODE_PRIVATE);
        IntentFilter filter = new IntentFilter(PERMISSION);
        filter.addAction(UsbManager.ACTION_USB_DEVICE_ATTACHED);
        filter.addAction(UsbManager.ACTION_USB_DEVICE_DETACHED);
        if (Build.VERSION.SDK_INT >= 33) activity.registerReceiver(receiver, filter, Context.RECEIVER_NOT_EXPORTED);
        else activity.registerReceiver(receiver, filter, "com.retroblast.tv.permission.USB_CONTROLLER_EVENTS", null);
    }

    void resume() {
        if (destroyed) return;
        resumed = true;
        discover();
    }

    void pause() {
        resumed = false;
        for (String path : new ArrayList<>(sessions.keySet())) stop(path);
        refreshRows();
    }

    void destroy() {
        pause();
        destroyed = true;
        activity.unregisterReceiver(receiver);
    }

    String[] devices() { return deviceRows.clone(); }

    synchronized String[] consumeEvents() {
        String[] result = new String[events.size() * 6];
        int position = 0;
        while (!events.isEmpty()) {
            String[] event = events.removeFirst();
            System.arraycopy(event, 0, result, position, 6);
            position += 6;
        }
        return result;
    }

    private synchronized void emit(String kind, long id, String a, String b, String c, String d) {
        if (events.size() >= 8192 && !"disconnect".equals(kind) && !"notice".equals(kind))
            throw new IllegalStateException("USB input queue overflow");
        events.addLast(new String[]{kind, Long.toString(id), a, b, c, d});
    }

    private void emitValue(String kind, long id, int index, float value) {
        emit(kind, id, Integer.toString(index), Float.toString(value), "", "");
    }

    void toggle(String path) {
        ui.post(() -> {
            if (destroyed || !resumed) return;
            UsbDevice device = usb.getDeviceList().get(path);
            if (device == null) {
                notifyUser("USB controller was disconnected.");
                discover();
                return;
            }
            if (sessions.containsKey(path)) {
                setModelMode(device, "normal");
                stop(path);
                status.put(path, "Normal Android input; OK for exclusive mode");
                refreshRows();
                return;
            }
            attempted.remove(path);
            status.remove(path);
            setModelMode(device, "exclusive");
            discover();
        });
    }

    private static String modelKey(UsbDevice device) {
        return String.format(Locale.ROOT, "%04x:%04x", device.getVendorId(), device.getProductId());
    }

    private void setModelMode(UsbDevice device, String mode) {
        preferences.edit().putString(modelKey(device), mode).apply();
    }

    private static UsbEndpoint inputEndpoint(UsbInterface intf) {
        for (int i = 0; i < intf.getEndpointCount(); ++i) {
            UsbEndpoint endpoint = intf.getEndpoint(i);
            if (endpoint.getDirection() == UsbConstants.USB_DIR_IN &&
                    endpoint.getType() == UsbConstants.USB_ENDPOINT_XFER_INT) return endpoint;
        }
        return null;
    }

    private static boolean candidate(UsbDevice device) {
        if (device.getConfigurationCount() != 1 || device.getInterfaceCount() != 1) return false;
        UsbInterface intf = device.getInterface(0);
        return intf.getInterfaceClass() == UsbConstants.USB_CLASS_HID &&
                intf.getInterfaceSubclass() == 0 && intf.getInterfaceProtocol() == 0 && inputEndpoint(intf) != null;
    }

    private void discover() {
        if (destroyed) return;
        Map<String, UsbDevice> devices = usb.getDeviceList();
        for (String path : new ArrayList<>(sessions.keySet()))
            if (!devices.containsKey(path)) stop(path);
        if (resumed) {
            List<UsbDevice> ordered = new ArrayList<>(devices.values());
            ordered.sort(Comparator.comparing(UsbDevice::getDeviceName));
            for (UsbDevice device : ordered) {
                String path = device.getDeviceName();
                if (!candidate(device) || sessions.containsKey(path) || attempted.contains(path)) continue;
                String mode = preferences.getString(modelKey(device), "ask");
                if ("normal".equals(mode)) continue;
                if (!usb.hasPermission(device)) {
                    if (permissionDevice != null) continue;
                    permissionDevice = path;
                    status.put(path, "Waiting for Android USB permission");
                    Intent intent = new Intent(PERMISSION).setPackage(activity.getPackageName());
                    PendingIntent permission = PendingIntent.getBroadcast(activity, 0, intent,
                            PendingIntent.FLAG_UPDATE_CURRENT | PendingIntent.FLAG_MUTABLE);
                    try {
                        usb.requestPermission(device, permission);
                    } catch (SecurityException error) {
                        permissionDevice = null;
                        fail(device, error.getMessage());
                    }
                    break;
                }
                attempted.add(path);
                try {
                    Session session = open(device, ordered);
                    sessions.put(path, session);
                    setModelMode(device, "exclusive");
                    status.put(path, "EXCLUSIVE - OK for normal Android input");
                    session.start();
                    notifyUser("Exclusive USB controller: " + displayName(device));
                } catch (IllegalArgumentException | IllegalStateException | SecurityException error) {
                    stop(path);
                    fail(device, error.getMessage());
                }
            }
        }
        refreshRows();
    }

    private void fail(UsbDevice device, String reason) {
        String message = "Exclusive USB unavailable: " + (reason == null ? "unknown USB error" : reason);
        attempted.add(device.getDeviceName());
        status.put(device.getDeviceName(), message);
        Log.e(TAG, displayName(device) + ": " + message);
        notifyUser(message);
    }

    private static String displayName(UsbDevice device) {
        String name = device.getProductName();
        return (name == null || name.trim().isEmpty() ? "USB controller" : name.trim()) + " [" + modelKey(device) + "]";
    }

    private void notifyUser(String message) {
        Toast.makeText(activity, message, Toast.LENGTH_LONG).show();
        emit("notice", 0, message, "", "", "");
    }

    private void refreshRows() {
        List<String> rows = new ArrayList<>();
        List<UsbDevice> devices = new ArrayList<>(usb.getDeviceList().values());
        devices.sort(Comparator.comparing(UsbDevice::getDeviceName));
        for (UsbDevice device : devices) {
            boolean hid = false;
            for (int i = 0; i < device.getInterfaceCount(); ++i)
                hid |= device.getInterface(i).getInterfaceClass() == UsbConstants.USB_CLASS_HID;
            if (!hid) continue;
            rows.add(device.getDeviceName());
            rows.add(displayName(device));
            rows.add(status.getOrDefault(device.getDeviceName(), candidate(device) ?
                    "Normal Android input; OK for exclusive mode" :
                    "Unsupported: requires one non-boot HID controller interface"));
            rows.add(candidate(device) ? "1" : "0");
        }
        deviceRows = rows.toArray(new String[0]);
    }

    private Session open(UsbDevice device, List<UsbDevice> devices) {
        UsbDeviceConnection connection = usb.openDevice(device);
        if (connection == null) throw new IllegalStateException("Android could not open this USB device");
        UsbInterface intf = device.getInterface(0);
        boolean claimAttempted = false;
        try {
            int length = reportDescriptorLength(connection.getRawDescriptors(), intf.getId());
            // Interface-recipient descriptor requests also require ownership on Android's USB host driver.
            claimAttempted = true;
            if (!connection.claimInterface(intf, true))
                throw new IllegalStateException("Android refused exclusive access to the controller");
            UsbEndpoint endpoint = inputEndpoint(intf);
            byte[] descriptor = readReportDescriptor(device, connection, intf, endpoint, length);
            HidGamepadDescriptor decoder = HidGamepadDescriptor.parse(descriptor);
            if (decoder.inputReportBytes() > endpoint.getMaxPacketSize())
                throw new IllegalArgumentException("Multi-packet HID reports are not supported");
            String serial = device.getSerialNumber();
            int ordinal = 0;
            for (UsbDevice other : devices) {
                if (other.getDeviceName().equals(device.getDeviceName())) break;
                if (modelKey(other).equals(modelKey(device))) ++ordinal;
            }
            String key = "rawjoy:usb-hid:" + modelKey(device) + ":" +
                    (serial == null || serial.isEmpty() ? "unit-" + ordinal : serial);
            return new Session(device, connection, intf, endpoint, decoder, key);
        } catch (RuntimeException error) {
            if (claimAttempted) release(connection, intf);
            connection.close();
            throw error;
        }
    }

    private static byte[] readReportDescriptor(UsbDevice device, UsbDeviceConnection connection,
                                               UsbInterface intf, UsbEndpoint endpoint, int length) {
        byte[] descriptor = new byte[length];
        int lastRead = -1;
        for (int attempt = 0; attempt < REPORT_DESCRIPTOR_RETRIES; ++attempt) {
            int requestType = attempt + 1 == REPORT_DESCRIPTOR_RETRIES ? 0x80 : 0x81;
            int read = connection.controlTransfer(requestType, 6, 0x2200, intf.getId(), descriptor, length, 1000);
            lastRead = read;
            if (read == length) return descriptor;
            if (read > 0 && read < length) {
                Log.w(TAG, displayName(device) + ": short HID report descriptor (" + read + " < " + length + ")");
                return Arrays.copyOf(descriptor, read);
            }
            if (attempt + 1 < REPORT_DESCRIPTOR_RETRIES) {
                try {
                    Thread.sleep(40L);
                } catch (InterruptedException interrupted) {
                    Thread.currentThread().interrupt();
                    break;
                }
            }
        }
        byte[] fallback = fallbackReportDescriptor(device.getVendorId(), device.getProductId(),
                length, endpoint.getMaxPacketSize());
        if (fallback != null) {
            Log.w(TAG, displayName(device) + ": GET_DESCRIPTOR(HID_REPORT) returned " + lastRead +
                    " (expected " + length + "); using built-in HID descriptor");
            return fallback;
        }
        throw new IllegalArgumentException("Cannot read HID report descriptor (read=" + lastRead +
                ", expected=" + length + ")");
    }

    static byte[] fallbackReportDescriptor(int vendorId, int productId, int expectedLength, int maxPacketSize) {
        if (vendorId == 0x081f && productId == 0xe401 &&
                expectedLength == FALLBACK_081F_E401_DESCRIPTOR.length && maxPacketSize >= 8) {
            return FALLBACK_081F_E401_DESCRIPTOR.clone();
        }
        return null;
    }

    static int reportDescriptorLength(byte[] descriptors, int interfaceId) {
        int currentInterface = -1;
        for (int offset = 0; offset + 2 <= descriptors.length;) {
            int length = descriptors[offset] & 0xff, type = descriptors[offset + 1] & 0xff;
            if (length < 2 || offset + length > descriptors.length)
                throw new IllegalArgumentException("Malformed USB configuration descriptor");
            if (type == 4 && length >= 9) currentInterface = descriptors[offset + 2] & 0xff;
            if (type == 0x21 && currentInterface == interfaceId && length >= 9) {
                int count = descriptors[offset + 5] & 0xff;
                if (6 + count * 3 > length) throw new IllegalArgumentException("Truncated HID class descriptor");
                for (int i = 0; i < count; ++i) {
                    int at = offset + 6 + i * 3;
                    if (at + 3 > offset + length) throw new IllegalArgumentException("Truncated HID class descriptor");
                    if ((descriptors[at] & 0xff) == 0x22) {
                        int size = (descriptors[at + 1] & 0xff) | ((descriptors[at + 2] & 0xff) << 8);
                        if (size == 0 || size > 16384) throw new IllegalArgumentException("Invalid HID descriptor length");
                        return size;
                    }
                }
            }
            offset += length;
        }
        throw new IllegalArgumentException("USB device has no HID report descriptor");
    }

    private void release(UsbDeviceConnection connection, UsbInterface intf) {
        if (!connection.releaseInterface(intf))
            Log.w(TAG, "USB interface release failed (device may have been unplugged)");
        int error = RetroBlastTvActivity.reconnectUsbKernelDriver(connection.getFileDescriptor(), intf.getId());
        if (error != 0 && error != 19 && error != 2) {
            String message = "Android USB driver reconnect failed (" + error + "); unplug and reconnect the controller.";
            Log.e(TAG, message);
            notifyUser(message);
        }
    }

    private void stop(String path) {
        Session session = sessions.remove(path);
        if (session != null) session.close();
    }

    private final class Session {
        final UsbDevice device;
        final UsbDeviceConnection connection;
        final UsbInterface intf;
        final UsbEndpoint endpoint;
        final HidGamepadDescriptor decoder;
        final String key;
        final long id;
        final Thread reader;
        volatile boolean running = true;

        Session(UsbDevice device, UsbDeviceConnection connection, UsbInterface intf, UsbEndpoint endpoint,
                HidGamepadDescriptor decoder, String key) {
            this.device = device;
            this.connection = connection;
            this.intf = intf;
            this.endpoint = endpoint;
            this.decoder = decoder;
            this.key = key;
            id = -1000000L - device.getDeviceId();
            reader = new Thread(this::readReports, "RetroBlast USB controller");
        }

        void start() {
            emit("connect", id, displayName(device), key,
                    Integer.toString(device.getVendorId()), Integer.toString(device.getProductId()));
            reader.start();
        }

        void readReports() {
            boolean[] buttons = new boolean[256], dpad = new boolean[4];
            float[] axes = new float[6];
            byte[] lastLoggedReport = null;
            int loggedReports = 0;
            int emptyOrErrorCount = 0;
            int lastLength = -999;
            String failure = null;
            int packetSize = endpoint.getMaxPacketSize();
            byte[] packet = new byte[packetSize];
            try {
                while (running) {
                    int length = connection.bulkTransfer(endpoint, packet, packetSize, 250);
                    if (!running) break;
                    lastLength = length;
                    if (length <= 0) {
                        if (!usb.getDeviceList().containsKey(device.getDeviceName())) {
                            throw new IllegalStateException("USB controller input disconnected");
                        }
                        if (++emptyOrErrorCount == 8 && loggedReports == 0) {
                            Log.w(TAG, displayName(device) + ": no HID reports after 8 reads (last=" + lastLength +
                                    ", ep=" + endpoint.getAddress() + ", maxPkt=" + packetSize + ")");
                        }
                        continue;
                    }
                    emptyOrErrorCount = 0;
                    byte[] report = length == packetSize ? packet : Arrays.copyOf(packet, length);
                    if (loggedReports < 20 && !Arrays.equals(report, lastLoggedReport)) {
                        lastLoggedReport = report.clone();
                        ++loggedReports;
                        StringBuilder hex = new StringBuilder();
                        for (int i = 0; i < length; ++i) {
                            if (i > 0) hex.append(' ');
                            hex.append(String.format(Locale.ROOT, "%02x", report[i] & 0xff));
                        }
                        Log.i(TAG, displayName(device) + " report #" + loggedReports + " (" + length + "B): " + hex);
                    }
                    HidGamepadDescriptor.State state = decoder.decode(report, length);
                    for (int i = 0; i < buttons.length; ++i) if (buttons[i] != state.buttons[i]) {
                        buttons[i] = state.buttons[i];
                        emitState("button", i, buttons[i] ? 1 : 0);
                    }
                    for (int i = 0; i < axes.length; ++i) if (axes[i] != state.axes[i]) {
                        axes[i] = state.axes[i];
                        emitState("axis", i, axes[i]);
                    }
                    for (int i = 0; i < dpad.length; ++i) if (dpad[i] != state.dpad[i]) {
                        dpad[i] = state.dpad[i];
                        emitState("dpad", i, dpad[i] ? 1 : 0);
                    }
                }
            } catch (IllegalArgumentException | IllegalStateException | SecurityException error) {
                if (running) failure = error.toString();
            } finally {
                if (failure != null) {
                    String message = failure;
                    ui.post(() -> {
                        if (sessions.get(device.getDeviceName()) != this) return;
                        stop(device.getDeviceName());
                        fail(device, message);
                        refreshRows();
                    });
                }
            }
        }

        void emitState(String kind, int index, float value) {
            synchronized (UsbControllerCapture.this) {
                if (running) emitValue(kind, id, index, value);
            }
        }

        void close() {
            synchronized (UsbControllerCapture.this) { running = false; }
            try {
                reader.join(1000);
            } catch (InterruptedException interrupted) {
                Thread.currentThread().interrupt();
                Log.e(TAG, "Interrupted while stopping USB input", interrupted);
            }
            if (reader.isAlive()) {
                connection.close();
                notifyUser("USB reader did not stop; reconnect the controller to restore Android input.");
            } else {
                release(connection, intf);
                connection.close();
            }
            emit("disconnect", id, "", "", "", "");
            attempted.remove(device.getDeviceName());
        }
    }
}
