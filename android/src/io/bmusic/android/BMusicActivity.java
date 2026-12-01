package io.bmusic.android;

import android.content.pm.ActivityInfo;
import org.libsdl.app.SDLActivity;

public final class BMusicActivity extends SDLActivity {
    public void setLandscapeMode(boolean landscape) {
        runOnUiThread(() -> setRequestedOrientation(landscape
                ? ActivityInfo.SCREEN_ORIENTATION_SENSOR_LANDSCAPE
                : ActivityInfo.SCREEN_ORIENTATION_SENSOR_PORTRAIT));
    }

    public void updateMediaSession(int state, long position, long duration, boolean canSkip,
                                   String title, String artist, String album, String artwork) {
        runOnUiThread(() -> MediaPlaybackService.publish(getApplicationContext(),
                new MediaPlaybackService.Snapshot(state, position, duration, canSkip, title, artist, album, artwork)));
    }
}
