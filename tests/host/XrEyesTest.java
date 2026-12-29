// SPDX-License-Identifier: GPL-3.0-or-later

package dev.pision.app;

import java.util.Arrays;
import java.util.Locale;

/**
 * The wearer's eyes as ikernel's --vision-eyes takes them (app/xr, XrEyes), on any computer with a JDK:
 *   javac --release 8 -cp android.jar -sourcepath app/src -d t app/src/dev/pision/app/BootStats.java \
 *     app/xr/src/dev/pision/app/XrEyes.java tests/host/XrEyesTest.java && java -cp t dev.pision.app.XrEyesTest
 * With "print" it prints two options for kernel/vision_eyes.cpp to read.
 */
public final class XrEyesTest {
    private static final float[] EYES = {1.2f, 0.9f, 1.1f, 1.3f, -0.032f, 0.01f, -0.02f, 0, 0.0871557f, 0, 0.9961947f,
        0.9f, 1.2f, 1.1f, 1.3f, 0.032f, 0.01f, -0.02f, 0, -0.0871557f, 0, 0.9961947f};

    private static void check(boolean ok, String what) {
        if (!ok) throw new AssertionError(what);
    }

    private static float[] with(int i, float v) {
        float[] f = EYES.clone();
        f[i] = v;
        return f;
    }

    public static void main(String[] args) {
        Locale.setDefault(Locale.GERMANY);  // where a decimal point is a comma
        String text = XrEyes.format(EYES);
        if (args.length > 0) {
            System.out.println(text);
            System.out.println(XrEyes.DEFAULT);
            return;
        }
        check(text.startsWith("1.200000,0.900000,1.100000,1.300000,-0.032000,") && text.split(";").length == 2, text);
        float[] back = XrEyes.parse(text);
        for (int i = 0; i < EYES.length; ++i) check(Math.abs(back[i] - EYES[i]) < 1e-6, "number " + i);
        check(XrEyes.format(XrEyes.parse(XrEyes.DEFAULT)) != null, "the usual eyes are usable");
        for (float[] bad : new float[][] {null, new float[21], with(0, 0), with(3, -1), with(12, 12), with(5, 0.2f),
                with(10, 0.5f), with(4, 0.04f), with(7, Float.NaN), with(1, Float.POSITIVE_INFINITY)})
            check(XrEyes.format(bad) == null, "refused: " + Arrays.toString(bad));
        for (String bad : new String[] {null, "", "x", text + ";", text.replace(';', ','), text.replace("1.2", "1.2,"),
                text.replace(';', ' ')})
            check(XrEyes.parse(bad) == null, "refused: " + bad);

        check(XrEyes.format(XrEyes.parse(XrEyes.NOMINAL)) != null, "a PICO's nominal eyes are usable");
        check(Math.abs(XrEyes.apart(XrEyes.parse(XrEyes.NOMINAL)) - 63) < 1e-3 && XrEyes.apart(null) == 0, "their distance");
        check(Math.abs(XrEyes.apart(EYES) - 64) < 1e-3, "in millimetres");
        check(XrEyes.same(EYES, with(4, -0.0321f)) && !XrEyes.same(EYES, with(4, -0.0325f)), "another wearer's distance");
        check(!XrEyes.same(EYES, with(2, 1.12f)) && !XrEyes.same(EYES, null), "another field of view");

        String even = XrEyes.DEFAULT;
        check("3360x1680@264".equals(XrEyes.panel(even, 1680, 0)) && "3360x1680@264".equals(XrEyes.panel(even, 1680, 2160)), "1680");
        check("2880x1440@264".equals(XrEyes.panel(even, 1680, 1450)) && "3360x1680@264".equals(XrEyes.panel(even, 1680, 1)), "limits");
        // A PICO Space Pro's: 95 degrees across and 86 down, so fewer rows than columns.
        check("4032x1712@264".equals(XrEyes.panel(XrEyes.NOMINAL, 2016, 2592)), "as many pixels a degree down as across: " + XrEyes.panel(XrEyes.NOMINAL, 2016, 2592));

        // ikernel takes the last; what follows the program's name is the program's.
        check(XrEyes.started(Arrays.<String>asList()) == null, "none");
        check(XrEyes.started(Arrays.asList("--log", "--vision-eyes", "--packages", "--refresh", "60")) == null, "a value is no option");
        check("b".equals(XrEyes.started(Arrays.asList("--vision-eyes", "a", "--packages", "--vision-eyes", "b"))), "the last");
        check(XrEyes.started(Arrays.asList("--panel", "1x1", "/sbin/launchd", "--vision-eyes", "a")) == null, "the program's");
        check(XrEyes.started(Arrays.asList("--vision-eyes")) == null, "without a value");
        System.out.println("XrEyesTest: ok");
    }
}
