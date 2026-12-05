package io.bmusic.android;

import android.content.Intent;
import android.content.pm.ActivityInfo;
import android.content.res.Configuration;
import android.media.projection.MediaProjectionConfig;
import android.media.projection.MediaProjectionManager;
import android.os.Build;
import android.os.Bundle;
import android.view.View;
import android.view.Window;
import android.view.WindowInsets;
import android.view.WindowInsetsController;
import android.view.WindowManager;

import org.libsdl.app.SDLActivity;

public final class BMusicActivity extends SDLActivity {
    private static final int PLAYBACK_CAPTURE = 4819;
    private int pendingCapture;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        showSystemBars();
    }

    @Override
    public void onWindowFocusChanged(boolean hasFocus) {
        super.onWindowFocusChanged(hasFocus);
        if (hasFocus) {
            showSystemBars();
        }
    }

    @Override
    public void onConfigurationChanged(Configuration configuration) {
        super.onConfigurationChanged(configuration);
        showSystemBars();
    }

    private void showSystemBars() {
        Window window = getWindow();
        window.clearFlags(WindowManager.LayoutParams.FLAG_FULLSCREEN);
        if (Build.VERSION.SDK_INT >= 30) {
            window.setDecorFitsSystemWindows(true);
            WindowInsetsController controller = window.getInsetsController();
            if (controller != null) {
                controller.setSystemBarsBehavior(WindowInsetsController.BEHAVIOR_DEFAULT);
                controller.show(WindowInsets.Type.systemBars());
            }
        } else {
            window.getDecorView().setSystemUiVisibility(View.SYSTEM_UI_FLAG_LAYOUT_STABLE);
        }
    }

    public void setLandscapeMode(boolean landscape) {
        runOnUiThread(() -> setRequestedOrientation(landscape
                ? ActivityInfo.SCREEN_ORIENTATION_SENSOR_LANDSCAPE
                : ActivityInfo.SCREEN_ORIENTATION_SENSOR_PORTRAIT));
    }

    public void startPlaybackCapture(int request) {
        runOnUiThread(() -> {
            if (pendingCapture != 0 || Build.VERSION.SDK_INT < 29 || isFinishing()) {
                PlaybackCaptureService.nativeFinished(request, 2, null, 0);
                return;
            }
            MediaProjectionManager manager = getSystemService(MediaProjectionManager.class);
            try {
                pendingCapture = request;
                PlaybackCaptureService.prepare(request);
                Intent consent = Build.VERSION.SDK_INT >= 34
                        ? manager.createScreenCaptureIntent(MediaProjectionConfig.createConfigForDefaultDisplay())
                        : manager.createScreenCaptureIntent();
                startActivityForResult(consent, PLAYBACK_CAPTURE);
            } catch (RuntimeException error) {
                pendingCapture = 0;
                PlaybackCaptureService.cancel(request);
                PlaybackCaptureService.nativeFinished(request, 2, null, 0);
            }
        });
    }

    public void cancelPlaybackCapture(int request) {
        runOnUiThread(() -> PlaybackCaptureService.cancel(request));
    }

    @Override
    protected void onActivityResult(int code, int result, Intent data) {
        super.onActivityResult(code, result, data);
        if (code != PLAYBACK_CAPTURE || pendingCapture == 0) {
            return;
        }
        int request = pendingCapture;
        pendingCapture = 0;
        if (result == RESULT_OK && data != null) {
            PlaybackCaptureService.start(this, request, data);
        } else {
            PlaybackCaptureService.cancel(request);
            PlaybackCaptureService.nativeFinished(request, 1, null, 0);
        }
    }

    public void updateMediaSession(int state, long position, long duration, boolean canSkip,
                                   String title, String artist, String album, String artwork) {
        runOnUiThread(() -> MediaPlaybackService.publish(getApplicationContext(),
                new MediaPlaybackService.Snapshot(state, position, duration, canSkip, title, artist, album, artwork)));
    }
}
