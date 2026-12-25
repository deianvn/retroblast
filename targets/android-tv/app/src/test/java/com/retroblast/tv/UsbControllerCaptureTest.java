package com.retroblast.tv;

import org.junit.Test;
import static org.junit.Assert.*;

public final class UsbControllerCaptureTest {
    @Test
    public void findsReportDescriptorForTheSelectedInterface() {
        byte[] descriptors = {
                9, 4, 0, 0, 1, 3, 0, 0, 0,
                9, 0x21, 0x11, 1, 0, 1, 0x22, 100, 0,
                9, 4, 1, 0, 1, 3, 0, 0, 0,
                9, 0x21, 0x11, 1, 0, 1, 0x22, (byte) 200, 1};
        assertEquals(100, UsbControllerCapture.reportDescriptorLength(descriptors, 0));
        assertEquals(456, UsbControllerCapture.reportDescriptorLength(descriptors, 1));
        assertThrows(IllegalArgumentException.class, () -> UsbControllerCapture.reportDescriptorLength(descriptors, 2));
    }

    @Test
    public void rejectsTruncatedAndUnboundedUsbDescriptors() {
        for (byte[] bytes : new byte[][]{
                {0, 4}, {9, 4, 0}, {},
                {9, 4, 0, 0, 1, 3, 0, 0, 0, 9, 0x21, 0x11, 1, 0, 2, 0x22, 50, 0},
                {9, 4, 0, 0, 1, 3, 0, 0, 0, 9, 0x21, 0x11, 1, 0, 1, 0x22, 0, 0}}) {
            assertThrows(IllegalArgumentException.class, () -> UsbControllerCapture.reportDescriptorLength(bytes, 0));
        }
    }

    @Test
    public void fallbackDescriptorForKnownCloneParsesAndMatchesSize() {
        byte[] fallback = UsbControllerCapture.fallbackReportDescriptor(0x081f, 0xe401, 98, 8);
        assertNotNull(fallback);
        assertEquals(98, fallback.length);
        HidGamepadDescriptor decoder = HidGamepadDescriptor.parse(fallback);
        assertEquals(8, decoder.inputReportBytes());
        HidGamepadDescriptor.State state = decoder.decode(new byte[]{(byte) 0xff, 0x00, 0, (byte) 0x80, (byte) 0x80, (byte) 0x8f, 0x01, 0}, 8);
        assertEquals(1.0f, state.axes[0], 0.0f);
        assertEquals(-1.0f, state.axes[1], 0.0f);
        assertTrue(state.buttons[3]);
        assertTrue(state.buttons[4]);
        assertNull(UsbControllerCapture.fallbackReportDescriptor(0x081f, 0xe401, 99, 8));
        assertNull(UsbControllerCapture.fallbackReportDescriptor(0x054c, 0x09cc, 98, 8));
    }
}
