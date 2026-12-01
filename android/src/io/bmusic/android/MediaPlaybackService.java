package io.bmusic.android;

import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.app.Service;
import android.content.Context;
import android.content.Intent;
import android.content.pm.ServiceInfo;
import android.graphics.Bitmap;
import android.graphics.ImageDecoder;
import android.media.AudioAttributes;
import android.media.AudioFocusRequest;
import android.media.AudioManager;
import android.media.MediaMetadata;
import android.media.session.MediaSession;
import android.media.session.PlaybackState;
import android.os.Build;
import android.os.IBinder;
import android.os.PowerManager;
import android.os.SystemClock;
import android.util.Log;
import android.view.KeyEvent;

import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.net.HttpURLConnection;
import java.net.URL;
import java.nio.ByteBuffer;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.Future;

public final class MediaPlaybackService extends Service {
    private static final String TAG = "BMusicMedia";
    private static final String CHANNEL = "music-playback";
    private static final int NOTIFICATION = 4001;
    private static final int PLAY = 1;
    private static final int PAUSE = 2;
    private static final int PREVIOUS = 3;
    private static final int NEXT = 4;
    private static final int SEEK = 5;
    private static final int DISMISS = 6;
    private static final int ARTWORK_SIZE = 320;
    private static final int ARTWORK_MAX_BYTES = 4 * 1024 * 1024;

    static final class Snapshot {
        final int state;
        final long position;
        final long duration;
        final boolean canSkip;
        final String title;
        final String artist;
        final String album;
        final String artwork;

        Snapshot(int state, long position, long duration, boolean canSkip, String title, String artist,
                 String album, String artwork) {
            this.state = state;
            this.position = position;
            this.duration = duration;
            this.canSkip = canSkip;
            this.title = title;
            this.artist = artist;
            this.album = album;
            this.artwork = artwork;
        }

        boolean playing() {
            return state == PlaybackState.STATE_PLAYING || state == PlaybackState.STATE_BUFFERING;
        }

        boolean present() {
            return state != PlaybackState.STATE_NONE;
        }

        boolean sameMetadata(Snapshot other) {
            return other != null && duration == other.duration && title.equals(other.title)
                    && artist.equals(other.artist) && album.equals(other.album) && artwork.equals(other.artwork);
        }
    }

    // The Activity and Service share the main looper and the native player runs on the SDL thread.
    private static MediaPlaybackService instance;
    private static Snapshot latest;
    private static boolean starting;
    private static boolean dismissed;
    private MediaSession session;
    private NotificationManager notifications;
    private AudioManager audio;
    private AudioFocusRequest focusRequest;
    private PowerManager.WakeLock playbackWakeLock;
    private PendingIntent openApp;
    private Snapshot displayed;
    private final ExecutorService artworkLoader = Executors.newSingleThreadExecutor();
    private Future<?> artworkTask;
    private int artworkGeneration;
    private String artworkSource = "";
    private Bitmap artwork;
    private boolean foreground;
    private boolean holdingFocus;

    private static native void nativeCommand(int command, long value);

    static void publish(Context context, Snapshot snapshot) {
        latest = snapshot;
        if (snapshot.playing()) {
            dismissed = false;
        }
        if (instance != null) {
            instance.sync(snapshot);
        } else if (!starting && snapshot.playing()) {
            starting = true;
            try {
                context.startForegroundService(new Intent(context, MediaPlaybackService.class));
            } catch (IllegalStateException | SecurityException error) {
                starting = false;
                Log.w(TAG, "Unable to start the playback service", error);
            }
        }
    }

    @Override
    public void onCreate() {
        super.onCreate();
        instance = this;
        notifications = getSystemService(NotificationManager.class);
        audio = getSystemService(AudioManager.class);
        playbackWakeLock = getSystemService(PowerManager.class)
                .newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, getPackageName() + ":playback");
        playbackWakeLock.setReferenceCounted(false);
        notifications.createNotificationChannel(
                new NotificationChannel(CHANNEL, "音乐播放", NotificationManager.IMPORTANCE_LOW));
        focusRequest = new AudioFocusRequest.Builder(AudioManager.AUDIOFOCUS_GAIN)
                .setAudioAttributes(new AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_MEDIA)
                        .setContentType(AudioAttributes.CONTENT_TYPE_MUSIC).build())
                .setWillPauseWhenDucked(true)
                .setOnAudioFocusChangeListener(change -> {
                    if (change < 0 && holdingFocus) {
                        nativeCommand(PAUSE, 0);
                    }
                })
                .build();

        Intent activity = new Intent(this, BMusicActivity.class)
                .addFlags(Intent.FLAG_ACTIVITY_CLEAR_TOP | Intent.FLAG_ACTIVITY_SINGLE_TOP);
        openApp = PendingIntent.getActivity(this, 0, activity, PendingIntent.FLAG_IMMUTABLE);
        session = new MediaSession(this, "B Music");
        session.setSessionActivity(openApp);
        session.setCallback(new MediaSession.Callback() {
            @Override public boolean onMediaButtonEvent(Intent intent) {
                KeyEvent event = intent.getParcelableExtra(Intent.EXTRA_KEY_EVENT);
                if (event != null && (event.getKeyCode() == KeyEvent.KEYCODE_MEDIA_PLAY_PAUSE
                        || event.getKeyCode() == KeyEvent.KEYCODE_HEADSETHOOK)) {
                    if (event.getAction() == KeyEvent.ACTION_DOWN && event.getRepeatCount() == 0
                            && latest != null && latest.present()) {
                        nativeCommand(latest.playing() ? PAUSE : PLAY, 0);
                    }
                    return true;
                }
                return super.onMediaButtonEvent(intent);
            }
            @Override public void onPlay() { nativeCommand(PLAY, 0); }
            @Override public void onPause() { nativeCommand(PAUSE, 0); }
            @Override public void onStop() { nativeCommand(PAUSE, 0); }
            @Override public void onSkipToPrevious() { nativeCommand(PREVIOUS, 0); }
            @Override public void onSkipToNext() { nativeCommand(NEXT, 0); }
            @Override public void onSeekTo(long position) { nativeCommand(SEEK, position); }
        });
    }

    @Override
    public int onStartCommand(Intent intent, int flags, int startId) {
        if (starting) {
            starting = false;
            try {
                promote(notification(latest));
            } catch (IllegalStateException | SecurityException error) {
                Log.w(TAG, "Unable to promote the playback service", error);
                stopSelf();
                return START_NOT_STICKY;
            }
        }
        Snapshot snapshot = latest;
        if (snapshot == null || !snapshot.present()) {
            stopSelf();
            return START_NOT_STICKY;
        }
        int command = intent == null ? 0 : intent.getIntExtra("command", 0);
        if (command == DISMISS && !snapshot.playing()) {
            dismissed = true;
            stopSelf();
        } else {
            if (command >= PLAY && command <= NEXT) {
                nativeCommand(command, 0);
            }
            sync(snapshot);
        }
        return START_NOT_STICKY;
    }

    private void sync(Snapshot snapshot) {
        if (!snapshot.present() || dismissed) {
            stopSelf();
            return;
        }
        boolean metadataChanged = !snapshot.sameMetadata(displayed);
        boolean notificationChanged = metadataChanged || displayed.state != snapshot.state
                || displayed.canSkip != snapshot.canSkip;
        if (metadataChanged) {
            updateArtwork(snapshot.artwork);
            publishMetadata(snapshot);
        }

        long actions = PlaybackState.ACTION_PLAY | PlaybackState.ACTION_PAUSE | PlaybackState.ACTION_PLAY_PAUSE
                | PlaybackState.ACTION_STOP;
        if (snapshot.duration > 0) {
            actions |= PlaybackState.ACTION_SEEK_TO;
        }
        if (snapshot.canSkip) {
            actions |= PlaybackState.ACTION_SKIP_TO_PREVIOUS | PlaybackState.ACTION_SKIP_TO_NEXT;
        }
        session.setPlaybackState(new PlaybackState.Builder().setActions(actions)
                .setState(snapshot.state, snapshot.position, snapshot.state == PlaybackState.STATE_PLAYING ? 1f : 0f,
                        SystemClock.elapsedRealtime())
                .build());
        if (!session.isActive()) {
            session.setActive(true);
        }
        displayed = snapshot;

        if (snapshot.playing() && !foreground) {
            try {
                promote(notification(snapshot));
            } catch (IllegalStateException | SecurityException error) {
                Log.w(TAG, "Unable to enter foreground", error);
                stopSelf();
                return;
            }
        }
        if (snapshot.playing() && !holdingFocus) {
            holdingFocus = audio.requestAudioFocus(focusRequest) == AudioManager.AUDIOFOCUS_REQUEST_GRANTED;
            if (holdingFocus) {
                playbackWakeLock.acquire();
            } else {
                nativeCommand(PAUSE, 0);
            }
        } else if (!snapshot.playing()) {
            releaseFocus();
            if (foreground) {
                stopForeground(STOP_FOREGROUND_DETACH);
                foreground = false;
                notificationChanged = true;
            }
        }
        if (notificationChanged) {
            notifications.notify(NOTIFICATION, notification(snapshot));
        }
    }

    private void publishMetadata(Snapshot snapshot) {
        MediaMetadata.Builder metadata = new MediaMetadata.Builder()
                .putString(MediaMetadata.METADATA_KEY_TITLE, snapshot.title)
                .putString(MediaMetadata.METADATA_KEY_ARTIST, snapshot.artist)
                .putString(MediaMetadata.METADATA_KEY_ALBUM, snapshot.album);
        if (snapshot.duration > 0) {
            metadata.putLong(MediaMetadata.METADATA_KEY_DURATION, snapshot.duration);
        }
        if (artwork != null) {
            metadata.putBitmap(MediaMetadata.METADATA_KEY_ALBUM_ART, artwork);
        }
        session.setMetadata(metadata.build());
    }

    private void updateArtwork(String source) {
        if (source.equals(artworkSource)) {
            return;
        }
        artworkSource = source;
        artwork = null;
        int generation = ++artworkGeneration;
        if (artworkTask != null) {
            artworkTask.cancel(true);
            artworkTask = null;
        }
        if (source.isEmpty()) {
            return;
        }
        artworkTask = artworkLoader.submit(() -> {
            Bitmap image;
            try {
                image = loadArtwork(source);
            } catch (IOException | IllegalArgumentException error) {
                if (!Thread.currentThread().isInterrupted()) {
                    Log.d(TAG, "Unable to load album artwork");
                }
                return;
            }
            getMainExecutor().execute(() -> {
                if (instance == this && !dismissed && generation == artworkGeneration
                        && displayed != null && latest != null && latest.present()) {
                    artwork = image;
                    publishMetadata(displayed);
                    notifications.notify(NOTIFICATION, notification(displayed));
                }
            });
        });
    }

    private static Bitmap loadArtwork(String source) throws IOException {
        URL url = new URL(source.startsWith("http://") ? "https://" + source.substring(7) : source);
        HttpURLConnection connection = (HttpURLConnection) url.openConnection();
        connection.setConnectTimeout(5000);
        connection.setReadTimeout(5000);
        byte[] encoded;
        try (InputStream input = connection.getInputStream();
             ByteArrayOutputStream buffer = new ByteArrayOutputStream()) {
            byte[] block = new byte[8192];
            for (int count; (count = input.read(block)) != -1;) {
                if (Thread.currentThread().isInterrupted() || count > ARTWORK_MAX_BYTES - buffer.size()) {
                    throw new IOException("Artwork download interrupted or too large");
                }
                buffer.write(block, 0, count);
            }
            encoded = buffer.toByteArray();
        } finally {
            connection.disconnect();
        }
        return ImageDecoder.decodeBitmap(ImageDecoder.createSource(ByteBuffer.wrap(encoded)), (decoder, info, origin) -> {
            decoder.setAllocator(ImageDecoder.ALLOCATOR_SOFTWARE);
            int width = info.getSize().getWidth();
            int height = info.getSize().getHeight();
            int longest = Math.max(width, height);
            if (longest > ARTWORK_SIZE) {
                double scale = (double) ARTWORK_SIZE / longest;
                decoder.setTargetSize(Math.max(1, (int) Math.round(width * scale)),
                        Math.max(1, (int) Math.round(height * scale)));
            }
        });
    }

    private void promote(Notification notification) {
        if (Build.VERSION.SDK_INT >= 29) {
            startForeground(NOTIFICATION, notification, ServiceInfo.FOREGROUND_SERVICE_TYPE_MEDIA_PLAYBACK);
        } else {
            startForeground(NOTIFICATION, notification);
        }
        foreground = true;
    }

    private Notification notification(Snapshot snapshot) {
        boolean playing = snapshot != null && snapshot.playing();
        boolean canSkip = snapshot != null && snapshot.canSkip;
        Notification.Builder builder = new Notification.Builder(this, CHANNEL)
                .setSmallIcon(android.R.drawable.ic_media_play)
                .setContentTitle(snapshot == null || snapshot.title.isEmpty() ? "B Music" : snapshot.title)
                .setContentText(snapshot == null ? "" : snapshot.artist)
                .setOnlyAlertOnce(true)
                .setOngoing(playing)
                .setShowWhen(false)
                .setVisibility(Notification.VISIBILITY_PUBLIC)
                .setCategory(Notification.CATEGORY_TRANSPORT)
                .setDeleteIntent(control(DISMISS))
                .setContentIntent(openApp);
        if (snapshot != null && snapshot.artwork.equals(artworkSource) && artwork != null) {
            builder.setLargeIcon(artwork);
        }
        if (canSkip) {
            builder.addAction(new Notification.Action.Builder(android.R.drawable.ic_media_previous,
                    "上一首", control(PREVIOUS)).build());
        }
        builder.addAction(new Notification.Action.Builder(
                playing ? android.R.drawable.ic_media_pause : android.R.drawable.ic_media_play,
                playing ? "暂停" : "播放", control(playing ? PAUSE : PLAY)).build());
        if (canSkip) {
            builder.addAction(new Notification.Action.Builder(android.R.drawable.ic_media_next,
                    "下一首", control(NEXT)).build());
        }
        return builder.setStyle(new Notification.MediaStyle().setMediaSession(session.getSessionToken())
                .setShowActionsInCompactView(canSkip ? new int[]{0, 1, 2} : new int[]{0})).build();
    }

    private PendingIntent control(int command) {
        Intent intent = new Intent(this, MediaPlaybackService.class).putExtra("command", command);
        return PendingIntent.getService(this, command, intent,
                PendingIntent.FLAG_IMMUTABLE | PendingIntent.FLAG_UPDATE_CURRENT);
    }

    private void releaseFocus() {
        if (playbackWakeLock.isHeld()) {
            playbackWakeLock.release();
        }
        if (holdingFocus) {
            holdingFocus = false;
            audio.abandonAudioFocusRequest(focusRequest);
        }
    }

    @Override
    public IBinder onBind(Intent intent) {
        return null;
    }

    @Override
    public void onDestroy() {
        instance = null;
        artworkLoader.shutdownNow();
        releaseFocus();
        session.release();
        stopForeground(STOP_FOREGROUND_REMOVE);
        notifications.cancel(NOTIFICATION);
        super.onDestroy();
    }
}
