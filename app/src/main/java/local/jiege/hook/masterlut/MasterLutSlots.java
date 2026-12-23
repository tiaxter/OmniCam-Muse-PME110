package local.jiege.hook.masterlut;

import android.hardware.camera2.CaptureRequest;
import de.robv.android.xposed.XC_MethodHook;
import de.robv.android.xposed.XposedBridge;
import de.robv.android.xposed.XposedHelpers;
import java.lang.reflect.Method;
import java.lang.reflect.Modifier;
import java.util.Arrays;
import local.jiege.hook.common.Log;
import local.jiege.hook.common.Symbols;
import local.jiege.hook.filters.FilterScope;

/**
 * Master LUT slots: the module's own tables in the stock master BasicTone chain, Pre before the stock
 * adjustments (SC 影调 / 饱和度, CWCM 冷暖 / 青品) and Post after them. The tables and the capture and
 * preview hooks are native (master_lut_slots.cpp); this half hands it the parameters, marks which preview
 * tables are master ones, and recombines the preview table when a parameter changes.
 *
 * Preview: Lut3dDataManager initialises the combiner with the mode name (Lut3d.load) and recombines
 * through CombineLutHelper.process. A master recombination is bracketed by nativePreviewBegin / End; End
 * covers the stock path that copies the LMT without merging (every stock adjustment at zero).
 */
public final class MasterLutSlots {
    private static final String TAG = "MuseLutSlots";
    private static final String COMBINER = "com.oplus.ocs.camera.CombineLutHelper";

    /** Slot parameters; the order is the native Param enum. Each is -100..100, 0 = identity; FX_BLUE uses 0..100. */
    public enum Param { CONTRAST, FX_BLUE }

    private static final int[] values = new int[Param.values().length];
    private static volatile String previewMode;
    private static volatile Object lut3d;

    private MasterLutSlots() {}

    private static native void nativeSetParams(int[] values);
    private static native void nativePreviewBegin(boolean master);
    // MTK capture gate (native master_lut_slots.cpp): true while the camera is in master mode,
    // so the capture slots apply. On QTI the native side ignores it (per-frame gate instead).
    private static native void nativeSetMasterActive(boolean master);
    // MTK GR gate (native master_lut_slots.cpp): true while the camera is in GR mode, so the
    // GR SC∘CWCM table is swapped in resize()/load3D(). Mirrors nativeSetMasterActive; the
    // JNI name must match the C++ JNIEXPORT exactly. On QTI this flag is never set.
    private static native void nativeSetGrActive(boolean gr);
    /** GR adjustments, native GrParam order, each -100..100. */
    private static native void nativeSetGrParams(int[] params);
    private static native void nativePreviewEnd(float[] table, int size);

    /**
     * GR adjustments: shadow contrast, tone, highlight contrast, contrast (the first four arguments of
     * CombineLutHelper.process, which GR feeds from its own sliders), saturation, hue.
     */
    private static final int[] grParams = new int[6];
    private static final int GR_SATURATION = 4, GR_HUE = 5;
    // MTK has neither vendor tag in the com.oplus section, so the camera's request changes nothing.
    private static final String SATURATION_KEY = "com.oplus.controlSaturationLevel";
    private static final String HUE_KEY = "com.oplus.controlHueLevel";

    public static void installCamera(ClassLoader classLoader) {
        final Symbols symbols = Symbols.get();
        Log.guard(TAG, "parameters", () -> nativeSetParams(snapshot()));
        Log.guard(TAG, "GR colour", () -> hookGrColour(classLoader));
        Log.guard(TAG, "preview mode", () -> XposedBridge.hookMethod(symbols.method("Lut3d.load"), new XC_MethodHook() {
            @Override protected void beforeHookedMethod(MethodHookParam param) {
                lut3d = param.thisObject;
                previewMode = (String) param.args[2];
                Log.guard(TAG, "master active", () -> nativeSetMasterActive(FilterScope.isMasterMode(previewMode)));
                // MTK GR (PME110): Lut3d.load's mode arg is still "gr" here even though
                // GrModeHooks rewrites CameraEntry.enter("gr") to "professional" elsewhere,
                // so "gr".equals(previewMode) reliably identifies GR frames.
                Log.guard(TAG, "gr active", () -> nativeSetGrActive("gr".equals(previewMode)));
            }
        }));
        Log.guard(TAG, "preview table", () -> XposedBridge.hookAllMethods(XposedHelpers.findClass(COMBINER, classLoader), "process",
            new XC_MethodHook() {
                @Override protected void beforeHookedMethod(MethodHookParam param) {
                    boolean master = FilterScope.isMasterMode(previewMode);
                    if ("gr".equals(previewMode) && param.args.length > 5) {
                        synchronized (grParams) {
                            for (int i = 0; i < 4; i++) grParams[i] = (Integer) param.args[i];
                            nativeSetGrParams(grParams);
                        }
                    }
                    nativePreviewBegin(master);
                    Log.guard(TAG, "master active", () -> nativeSetMasterActive(master));
                }

                @Override protected void afterHookedMethod(MethodHookParam param) {
                    int[] size = null;
                    for (Object arg : param.args) if (arg instanceof int[]) size = (int[]) arg;
                    Object table = param.getResult();
                    nativePreviewEnd(table instanceof float[] ? (float[]) table : null, size != null && size.length > 0 ? size[0] : 0);
                }
            }));
    }

    /** GR saturation and hue, taken from the capture request keys the camera sets for them. */
    private static void hookGrColour(ClassLoader classLoader) throws Throwable {
        Class<?> session = XposedHelpers.findField(
            XposedHelpers.findClass("com.oplus.camera.module.BaseMode", classLoader), "W0").getType();
        XC_MethodHook hook = new XC_MethodHook() {
            @Override protected void beforeHookedMethod(MethodHookParam param) {
                String name = ((CaptureRequest.Key<?>) param.args[0]).getName();
                int index = SATURATION_KEY.equals(name) ? GR_SATURATION : HUE_KEY.equals(name) ? GR_HUE : -1;
                if (index < 0 || !(param.args[1] instanceof Integer)) return;
                int value = (Integer) param.args[1];
                synchronized (grParams) {
                    if (grParams[index] == value) return;
                    grParams[index] = value;
                    nativeSetGrParams(grParams);
                }
                if ("gr".equals(previewMode)) recombine();
            }
        };
        int hooked = 0;
        for (Method method : session.getDeclaredMethods()) {
            if (Modifier.isAbstract(method.getModifiers())
                || !Arrays.equals(method.getParameterTypes(), new Class<?>[] {CaptureRequest.Key.class, Object.class, boolean.class})) continue;
            XposedBridge.hookMethod(method, hook);
            hooked++;
        }
        Log.i(TAG, "GR colour hooks=" + hooked);
    }

    private static void recombine() {
        final Object target = lut3d;
        if (target == null) return;
        try {
            Symbols.get().call("Lut3d.update", target);
        } catch (Throwable error) {
            Log.e(TAG, "preview recombination failed", error);
        }
    }

    /** Sets one parameter (-100..100) for capture and preview, and recombines the preview table. */
    public static void set(Param param, int value) {
        int clamped = Math.max(-100, Math.min(100, value));
        synchronized (values) {
            if (values[param.ordinal()] == clamped) return;
            values[param.ordinal()] = clamped;
        }
        nativeSetParams(snapshot());
        // As the stock adjustments: their value callbacks recombine on the calling thread, so a drag
        // updates the preview live.
        if (FilterScope.isMasterMode(previewMode)) recombine();
    }

    public static int get(Param param) {
        synchronized (values) {
            return values[param.ordinal()];
        }
    }

    private static int[] snapshot() {
        synchronized (values) {
            return values.clone();
        }
    }
}
