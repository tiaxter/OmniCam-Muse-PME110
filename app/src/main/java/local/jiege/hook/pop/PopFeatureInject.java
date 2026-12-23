package local.jiege.hook.pop;

import de.robv.android.xposed.XC_MethodHook;
import de.robv.android.xposed.XposedHelpers;
import java.util.Set;
import local.jiege.hook.common.FeatureModeTracker;
import local.jiege.hook.common.Log;

/**
 * POP port (PME110): the retro feature presenter is never created because the adapted
 * feature protobuf is missing the {@code retro_camera_mode} mode-table entry.
 *
 * The chain: FeatureManager ({@code gb/e1.f}) normalizes the mode name to
 * "retro_camera_mode", looks up the mode config, and calls
 * {@code FeatureConfigureAdapter.getFeatureInfoList(entryType)} to get the feature-key
 * set. Without a mode-table entry the SDK falls back to the common config, whose
 * feature list lacks "com.oplus.camera.feature.retro_camera", so the FeatureFactory
 * never creates {@code Laj/c} (the retro presenter), {@code L1} never runs, {@code z9()}
 * never runs, the Polaroid frame is never built, and every post-capture UI-restore
 * call ({@code Q3(true)}) is skipped by PopUiGuard — the UI stays in "processing"
 * forever. This is the POP post-capture freeze.
 *
 * This hook injects the retro feature key into the returned set, so the factory
 * creates the presenter and the z9()/showUI path works unmodified. The factory only
 * creates {@code Laj/c} when the key is requested, and the FeatureManager only
 * iterates the list for the active mode, so the injection is safe.
 *
 * NOTE (2026-11-13): copying the PMA110 mode-table entries into the adapted protobuf
 * was tried in v4.4.4-pme110.6 and REVERTED — the camera crashed on startup because
 * the MTK SDK's Value parser hit a NumberFormatException on a QTI-only feature value
 * ("feature_video_neon_enable") inside the spliced entries. This hook is the fix;
 * the protobuf stays stock-shaped (top-level feature names only).
 *
 * MODE SCOPING (v4.4.4-pme110.14, blocking fix): the injection is restricted to the
 * retro_camera_mode only, via FeatureModeTracker. In .13 the unscoped injection
 * (all modes, together with GrFeatureInject) corrupted FeatureManager's presenter
 * generation and caused CameraMenuContainerBottom.h0() to NPE on every back press
 * (9 crashes in one session). Never inject unscoped.
 */
final class PopFeatureInject {
    private static final String TAG = "PopPort";
    private static final String SDK = "com.oplus.ocs.camera.";
    private static final String RETRO_FEATURE = "com.oplus.camera.feature.retro_camera";

    /**
     * Sends ULTRA_HDR_ENABLE for the modes in the capture HDR list. Camera 7.006.304 does not give
     * retroCamera this feature, and the SDR capture then hands HybridRaw's 10-bit P010 straight to
     * the encoder (green, banded photo).
     */
    private static final String HDR_FEATURE = "com.oplus.camera.feature.hdr_all_route";

    /**
     * The POP styles (instant film, Y2K, light leak, Portra...) are filters of the camera's own retroCamera
     * filter group. Without the filter presenter, selecting one moves the carousel and nothing else.
     */
    private static final String FILTER_FEATURE = "com.oplus.camera.feature.filter";

    /**
     * At every preview start the beauty presenter creates the preview effect engines and their textures.
     * Without it, leaving the camera and coming back to POP gives a black preview and no filters.
     */
    private static final String BEAUTY_FEATURE = "com.oplus.camera.feature.beauty";

    private PopFeatureInject() {}

    static void install(ClassLoader classLoader) {
        Class<?> adapter = XposedHelpers.findClass(SDK + "config.FeatureConfigureAdapter", classLoader);
        XposedHelpers.findAndHookMethod(adapter, "getFeatureInfoList", int.class,
            new XC_MethodHook() {
                @Override protected void afterHookedMethod(MethodHookParam param) throws Throwable {
                    // Mode-scoped: only inject when FeatureManager is generating retroCamera.
                    // NOTE: the mode name passed to generateFeatures is "retroCamera"
                    // (confirmed in .14 diagnostics), NOT "retro_camera_mode" — the latter
                    // is the SDK config name, not the mode name.
                    if (!FeatureModeTracker.isMode("retroCamera")) return;
                    Object result = param.getResult();
                    if (!(result instanceof Set)) return;
                    @SuppressWarnings("unchecked")
                    Set<Object> keys = (Set<Object>) result;
                    boolean retro = keys.add(RETRO_FEATURE);
                    boolean hdr = keys.add(HDR_FEATURE);
                    boolean filter = keys.add(FILTER_FEATURE);
                    boolean beauty = keys.add(BEAUTY_FEATURE);
                    if (retro || hdr || filter || beauty) {
                        Log.i(TAG, "POP features injected retro=" + retro + " hdr=" + hdr + " filter=" + filter
                            + " beauty=" + beauty);
                    }
                }
            });
        Log.i(TAG, "retro feature inject installed");
    }
}
