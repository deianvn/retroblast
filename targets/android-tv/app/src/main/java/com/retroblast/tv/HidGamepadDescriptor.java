package com.retroblast.tv;

import java.util.ArrayDeque;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.HashMap;
import java.util.List;
import java.util.Map;

final class HidGamepadDescriptor {
    static final class State {
        final boolean[] buttons = new boolean[256];
        final float[] axes = new float[6];
        final boolean[] dpad = new boolean[4];
    }

    private static final class Globals {
        int page, minimum, maximum, size, count, reportId;

        Globals copy() {
            Globals value = new Globals();
            value.page = page;
            value.minimum = minimum;
            value.maximum = maximum;
            value.size = size;
            value.count = count;
            value.reportId = reportId;
            return value;
        }
    }

    private static final class Field {
        final int report, offset, size, page, usage, minimum, maximum;
        int axis = -1;

        Field(Globals globals, int offset, int usage) {
            report = globals.reportId;
            this.offset = offset;
            size = globals.size;
            page = usage >>> 16;
            this.usage = usage & 0xffff;
            minimum = globals.minimum;
            maximum = globals.maximum;
        }
    }

    private final List<Field> fields;
    private final Map<Integer, Integer> reportBits;
    private final boolean reportIds;
    private final State state = new State();

    private HidGamepadDescriptor(List<Field> fields, Map<Integer, Integer> reportBits, boolean reportIds) {
        this.fields = fields;
        this.reportBits = reportBits;
        this.reportIds = reportIds;
    }

    static HidGamepadDescriptor parse(byte[] descriptor) {
        if (descriptor.length == 0 || descriptor.length > 16384)
            throw new IllegalArgumentException("Invalid HID descriptor size");
        Globals globals = new Globals();
        ArrayDeque<Globals> savedGlobals = new ArrayDeque<>();
        ArrayDeque<Boolean> collections = new ArrayDeque<>();
        List<Integer> usages = new ArrayList<>();
        int usageMinimum = -1, usageMaximum = -1;
        List<Field> fields = new ArrayList<>();
        Map<Integer, Integer> bits = new HashMap<>();
        boolean usesIds = false;
        for (int position = 0; position < descriptor.length;) {
            int prefix = descriptor[position++] & 0xff;
            if (prefix == 0xfe) throw new IllegalArgumentException("Long HID items are not supported");
            int size = prefix & 3;
            if (size == 3) size = 4;
            if (position + size > descriptor.length)
                throw new IllegalArgumentException("Truncated HID item");
            long unsigned = 0;
            for (int i = 0; i < size; ++i) unsigned |= (long) (descriptor[position++] & 0xff) << (i * 8);
            int value = (int) unsigned;
            int signed = size == 0 ? 0 : (int) (unsigned << (64 - size * 8) >> (64 - size * 8));
            int type = (prefix >> 2) & 3, tag = prefix >> 4;
            if (type == 1) {
                switch (tag) {
                    case 0: globals.page = value; break;
                    case 1: globals.minimum = signed; break;
                    case 2:
                        if (globals.minimum >= 0 && unsigned > Integer.MAX_VALUE)
                            throw new IllegalArgumentException("HID logical range is too large");
                        globals.maximum = globals.minimum < 0 ? signed : value;
                        break;
                    case 7: globals.size = value; break;
                    case 8:
                        if (value <= 0 || value > 255) throw new IllegalArgumentException("Invalid HID report ID");
                        globals.reportId = value;
                        usesIds = true;
                        break;
                    case 9: globals.count = value; break;
                    case 10: savedGlobals.push(globals.copy()); break;
                    case 11:
                        if (savedGlobals.isEmpty()) throw new IllegalArgumentException("Unbalanced HID global stack");
                        globals = savedGlobals.pop();
                        break;
                    default: break;
                }
            } else if (type == 2) {
                int usage = size == 4 ? value : (globals.page << 16) | (value & 0xffff);
                if (tag == 0) usages.add(usage);
                else if (tag == 1) usageMinimum = usage;
                else if (tag == 2) usageMaximum = usage;
                else throw new IllegalArgumentException("Unsupported HID local item");
            } else if (type == 0) {
                if (tag == 10) {
                    int usage = usages.isEmpty() ? usageMinimum : usages.get(0);
                    boolean gamepad = !collections.isEmpty() && collections.peek();
                    if (collections.isEmpty()) {
                        int page = usage >>> 16, id = usage & 0xffff;
                        if (value != 1 || page != 1 || (id != 4 && id != 5 && id != 8))
                            throw new IllegalArgumentException("Device includes a non-controller HID collection");
                        gamepad = true;
                    }
                    collections.push(gamepad);
                } else if (tag == 12) {
                    if (collections.isEmpty()) throw new IllegalArgumentException("Unbalanced HID collection");
                    collections.pop();
                } else if (tag == 8) {
                    if (collections.isEmpty() || !collections.peek())
                        throw new IllegalArgumentException("HID input outside a game controller collection");
                    if (globals.count < 0 || globals.count > 4096 || globals.size < 0 || globals.size > 32 ||
                            (long) globals.size * globals.count > 65536)
                        throw new IllegalArgumentException("HID report layout is too large");
                    int offset = bits.getOrDefault(globals.reportId, 0);
                    long end = (long) offset + (long) globals.size * globals.count;
                    if (end > 65536) throw new IllegalArgumentException("HID input report is too large");
                    bits.put(globals.reportId, (int) end);
                    boolean constant = (value & 1) != 0, variable = (value & 2) != 0;
                    for (int index = 0; index < globals.count && !constant; ++index) {
                        int usage = index < usages.size() ? usages.get(index) :
                                usageMinimum >= 0 && (long) usageMinimum + index <= usageMaximum ? usageMinimum + index :
                                usages.isEmpty() ? -1 : usages.get(usages.size() - 1);
                        int page = usage >>> 16, id = usage & 0xffff;
                        if (page == 7 || page == 12)
                            throw new IllegalArgumentException("Keyboard/media HID inputs cannot be claimed as a controller");
                        if (page == 9 || (page == 1 && id >= 0x30 && id <= 0x39)) {
                            if (!variable || globals.size == 0 || globals.maximum <= globals.minimum)
                                throw new IllegalArgumentException("Unsupported controller field encoding");
                            if (page == 9 && (id < 1 || id > 256))
                                throw new IllegalArgumentException("Controller has unsupported button usages");
                            if (page == 1 && id == 0x39 && globals.maximum - globals.minimum != 7)
                                throw new IllegalArgumentException("Only eight-direction HID hats are supported");
                            if (page == 1 && (value & 4) != 0)
                                throw new IllegalArgumentException("Relative controller axes are not supported");
                            fields.add(new Field(globals, offset + index * globals.size, usage));
                        }
                    }
                }
                usages.clear();
                usageMinimum = usageMaximum = -1;
            }
        }
        if (!collections.isEmpty() || !savedGlobals.isEmpty() || fields.isEmpty())
            throw new IllegalArgumentException("Incomplete or unsupported controller descriptor");
        if (usesIds && bits.containsKey(0)) throw new IllegalArgumentException("Mixed numbered and unnumbered reports");
        boolean hasRightAxes = fields.stream().anyMatch(field -> field.page == 1 && (field.usage == 0x33 || field.usage == 0x34));
        boolean[] axes = new boolean[6], buttons = new boolean[256];
        boolean hat = false;
        for (Field field : fields) {
            if (field.page == 9) {
                if (buttons[field.usage - 1]) throw new IllegalArgumentException("Duplicate HID button usage");
                buttons[field.usage - 1] = true;
            } else if (field.usage == 0x39) {
                if (hat) throw new IllegalArgumentException("Multiple HID hats are not supported");
                hat = true;
            } else {
                switch (field.usage) {
                    case 0x30: field.axis = 0; break;
                    case 0x31: field.axis = 1; break;
                    case 0x32: field.axis = hasRightAxes ? 4 : 2; break;
                    case 0x33: field.axis = 2; break;
                    case 0x34: field.axis = 3; break;
                    case 0x35: field.axis = hasRightAxes ? 5 : 3; break;
                    case 0x36: field.axis = 4; break;
                    case 0x37: field.axis = 5; break;
                    default: throw new IllegalArgumentException("Unsupported HID axis usage");
                }
                if (axes[field.axis]) throw new IllegalArgumentException("Ambiguous HID axis layout");
                axes[field.axis] = true;
            }
        }
        return new HidGamepadDescriptor(fields, bits, usesIds);
    }

    int inputReportBytes() {
        return reportBits.values().stream().mapToInt(bits -> (bits + 7) / 8 + (reportIds ? 1 : 0)).max().orElse(0);
    }

    State decode(byte[] report, int length) {
        if (length < 0 || length > report.length || (reportIds && length == 0))
            throw new IllegalArgumentException("Invalid HID report length");
        int id = reportIds ? report[0] & 0xff : 0;
        Integer bits = reportBits.get(id);
        if (bits == null) throw new IllegalArgumentException("Unknown HID input report ID");
        int start = reportIds ? 1 : 0;
        if (length < start + (bits + 7) / 8) throw new IllegalArgumentException("Truncated HID input report");
        for (Field field : fields) {
            if (field.report != id) continue;
            long value = 0;
            for (int bit = 0; bit < field.size; ++bit) {
                int at = field.offset + bit;
                value |= (long) ((report[start + at / 8] >> (at % 8)) & 1) << bit;
            }
            if (field.minimum < 0 && (value & (1L << (field.size - 1))) != 0) value -= 1L << field.size;
            if (field.page == 9) {
                state.buttons[field.usage - 1] = value != 0;
            } else if (field.usage == 0x39) {
                int direction = (int) value - field.minimum;
                Arrays.fill(state.dpad, false);
                if (direction >= 0 && direction < 8) {
                    state.dpad[0] = direction == 7 || direction <= 1;
                    state.dpad[1] = direction >= 3 && direction <= 5;
                    state.dpad[2] = direction >= 5;
                    state.dpad[3] = direction >= 1 && direction <= 3;
                }
            } else {
                double normalized = 2.0 * (value - field.minimum) / ((double) field.maximum - field.minimum) - 1.0;
                state.axes[field.axis] = (float) Math.max(-1, Math.min(1, normalized));
            }
        }
        return state;
    }
}
