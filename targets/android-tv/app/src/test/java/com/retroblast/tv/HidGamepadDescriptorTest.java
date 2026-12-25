package com.retroblast.tv;

import org.junit.Test;
import static org.junit.Assert.*;

public final class HidGamepadDescriptorTest {
    private static final String CLONE_DESCRIPTOR =
            "05010904a101a10275089502150026ff00350046ff0009300931810295038101" +
            "750195041500250135004501810165007501950a2501450105091901290a8102" +
            "0600ff7501950a2501450109018102c0a1027508950746ff0026ff0009029102c0c0";
    private static byte[] hex(String text) {
        byte[] bytes = new byte[text.length() / 2];
        for (int i = 0; i < bytes.length; ++i) bytes[i] = (byte) Integer.parseInt(text.substring(i * 2, i * 2 + 2), 16);
        return bytes;
    }

    @Test
    public void actualCloneDescriptorDecodesAxesAndTenButtons() {
        HidGamepadDescriptor descriptor = HidGamepadDescriptor.parse(hex(CLONE_DESCRIPTOR));
        assertEquals(8, descriptor.inputReportBytes());
        byte[] report = {(byte) 255, 0, 0, 0, 0, (byte) 0xf0, 0x3f, 0};
        HidGamepadDescriptor.State state = descriptor.decode(report, report.length);
        assertEquals(1, state.axes[0], 0);
        assertEquals(-1, state.axes[1], 0);
        for (int i = 0; i < 10; ++i) assertTrue(state.buttons[i]);
        assertFalse(state.buttons[10]);
        state = descriptor.decode(new byte[]{(byte) 128, (byte) 128, 0, 0, 0, 0, 0, 0}, 8);
        assertEquals(0, state.axes[0], 0.01);
        for (boolean pressed : state.buttons) assertFalse(pressed);
    }

    @Test
    public void actualCloneLiveReportsPreserveDpadAndSimultaneousButtons() {
        HidGamepadDescriptor descriptor = HidGamepadDescriptor.parse(hex(CLONE_DESCRIPTOR));
        HidGamepadDescriptor.State state = descriptor.decode(hex("7f7f0080800f0000"), 8);
        assertEquals(0, state.axes[0], 0.01);
        assertEquals(0, state.axes[1], 0.01);
        for (boolean pressed : state.buttons) assertFalse(pressed);
        state = descriptor.decode(hex("ff000080800f0000"), 8);
        assertEquals(1, state.axes[0], 0);
        assertEquals(-1, state.axes[1], 0);
        state = descriptor.decode(hex("7f7f0080808f0100"), 8);
        for (int i = 0; i < state.buttons.length; ++i)
            assertEquals("Only the shoulder and face button are pressed", i == 3 || i == 4, state.buttons[i]);
        state = descriptor.decode(hex("7f7f0080804f0200"), 8);
        assertTrue(state.buttons[2]);
        assertTrue(state.buttons[5]);
        assertFalse(state.buttons[3]);
        assertFalse(state.buttons[4]);
    }

    @Test
    public void numberedReportsPreserveOtherReportStateAndSignedAxes() {
        HidGamepadDescriptor descriptor = HidGamepadDescriptor.parse(hex(
                "05010905a101850105091901290815002501750195088102" +
                "85020501093009311581257f750895028102c0"));
        assertTrue(descriptor.decode(new byte[]{1, 2}, 2).buttons[1]);
        HidGamepadDescriptor.State state = descriptor.decode(new byte[]{2, (byte) 0x81, 0x7f}, 3);
        assertTrue(state.buttons[1]);
        assertEquals(-1, state.axes[0], 0);
        assertEquals(1, state.axes[1], 0);
        assertThrows(IllegalArgumentException.class, () -> descriptor.decode(new byte[]{2, 0}, 2));
        assertThrows(IllegalArgumentException.class, () -> descriptor.decode(new byte[]{3, 0}, 2));
    }

    @Test
    public void hatSupportsDiagonalsAndNullState() {
        HidGamepadDescriptor descriptor = HidGamepadDescriptor.parse(hex(
                "05010905a101093915002507750495018142750495018101c0"));
        HidGamepadDescriptor.State state = descriptor.decode(new byte[]{1}, 1);
        assertTrue(state.dpad[0]);
        assertTrue(state.dpad[3]);
        assertFalse(state.dpad[1]);
        state = descriptor.decode(new byte[]{8}, 1);
        for (boolean pressed : state.dpad) assertFalse(pressed);
    }

    @Test
    public void ignoresOutputOffsetsAndRestoresGlobalStack() {
        HidGamepadDescriptor descriptor = HidGamepadDescriptor.parse(hex(
                "05010905a10105091901290215002501750195029102a475089501b4" +
                "190129028102c0"));
        assertEquals(1, descriptor.inputReportBytes());
        assertTrue(descriptor.decode(new byte[]{2}, 1).buttons[1]);
    }

    @Test
    public void rejectsKeyboardMouseMixedAndMalformedLayouts() {
        for (String descriptor : new String[]{
                "05010906a10105071904290415002501750195018102c0",
                "05010902a10109301500257f750895018102c0",
                "05010905a101050c090115002501750195018102c0",
                "05010905a10109301500257f750895018106c0",
                "05010905a1017508", "fe", "b4"}) {
            assertThrows(descriptor, IllegalArgumentException.class, () -> HidGamepadDescriptor.parse(hex(descriptor)));
        }
    }
}
