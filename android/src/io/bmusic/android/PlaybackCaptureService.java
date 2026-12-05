package io.bmusic.android;

import android.app.Activity;
import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.Service;
import android.content.Context;
import android.content.Intent;
import android.content.pm.ServiceInfo;
import android.media.AudioAttributes;
import android.media.AudioFormat;
import android.media.AudioPlaybackCaptureConfiguration;
import android.media.AudioRecord;
import android.media.projection.MediaProjection;
import android.media.projection.MediaProjectionManager;
import android.os.Handler;
import android.os.IBinder;
import android.os.Looper;
import android.os.SystemClock;

public final class PlaybackCaptureService extends Service {
    private static final String CHANNEL = "playback-capture";
    private static final int NOTIFICATION = 4002;
    private static final int RATE = 48000;
    private static final int SECONDS = 6;
    private static final int OK = 0;
    private static final int CANCELLED = 1;
    private static final int FAILED = 2;

    private static int activeRequest;
    private static PlaybackCaptureService instance;
    private final Handler main = new Handler(Looper.getMainLooper());
    private Capture capture;

    static native void nativeStarted(int request);
    static native void nativeFinished(int request, int status, short[] samples, int sampleRate);

    static void prepare(int request) {
        activeRequest = request;
    }

    static void start(Context context, int request, Intent data) {
        if (activeRequest != request) {
            return;
        }
        try {
            context.startForegroundService(new Intent(context, PlaybackCaptureService.class)
                    .putExtra("request", request).putExtra("projection", data));
        } catch (RuntimeException error) {
            cancel(request);
            nativeFinished(request, FAILED, null, 0);
        }
    }

    static void cancel(int request) {
        if (activeRequest == request) {
            activeRequest = 0;
        }
        if (instance != null && instance.capture != null && instance.capture.request == request) {
            instance.finish(instance.capture, CANCELLED, null);
        }
    }

    @Override
    public void onCreate() {
        super.onCreate();
        instance = this;
    }

    @Override
    public int onStartCommand(Intent intent, int flags, int startId) {
        int request = intent == null ? 0 : intent.getIntExtra("request", 0);
        MediaProjection projection = null;
        try {
            getSystemService(NotificationManager.class).createNotificationChannel(
                    new NotificationChannel(CHANNEL, "系统声音识曲", NotificationManager.IMPORTANCE_LOW));
            Notification notification = new Notification.Builder(this, CHANNEL)
                    .setContentTitle("正在采集系统声音")
                    .setSmallIcon(android.R.drawable.ic_media_play)
                    .setOngoing(true).build();
            startForeground(NOTIFICATION, notification, ServiceInfo.FOREGROUND_SERVICE_TYPE_MEDIA_PROJECTION);
            if (request == 0 || request != activeRequest) {
                if (capture == null) {
                    stopSelf(startId);
                }
                return START_NOT_STICKY;
            }
            Intent data = intent.getParcelableExtra("projection");
            projection = getSystemService(MediaProjectionManager.class).getMediaProjection(Activity.RESULT_OK, data);
            if (projection == null) {
                throw new IllegalStateException("Playback capture was not authorized");
            }
            Capture next = new Capture(request, projection);
            projection.registerCallback(new MediaProjection.Callback() {
                @Override public void onStop() {
                    finish(next, CANCELLED, null);
                }
            }, main);
            capture = next;
            new Thread(() -> record(next), "B Music playback capture").start();
        } catch (RuntimeException error) {
            if (projection != null) {
                projection.stop();
            }
            if (activeRequest == request) {
                activeRequest = 0;
                nativeFinished(request, FAILED, null, 0);
            }
            stopSelf(startId);
        }
        return START_NOT_STICKY;
    }

    private void record(Capture session) {
        short[] samples = null;
        AudioRecord recorder = null;
        try {
            AudioPlaybackCaptureConfiguration playback = new AudioPlaybackCaptureConfiguration.Builder(session.projection)
                    .addMatchingUsage(AudioAttributes.USAGE_MEDIA)
                    .addMatchingUsage(AudioAttributes.USAGE_GAME)
                    .addMatchingUsage(AudioAttributes.USAGE_UNKNOWN)
                    .build();
            AudioFormat format = new AudioFormat.Builder().setEncoding(AudioFormat.ENCODING_PCM_16BIT)
                    .setSampleRate(RATE).setChannelMask(AudioFormat.CHANNEL_IN_MONO).build();
            int minBuffer = AudioRecord.getMinBufferSize(RATE, AudioFormat.CHANNEL_IN_MONO,
                    AudioFormat.ENCODING_PCM_16BIT);
            recorder = new AudioRecord.Builder().setAudioFormat(format)
                    .setBufferSizeInBytes(Math.max(minBuffer, RATE / 5))
                    .setAudioPlaybackCaptureConfig(playback).build();
            if (!session.stopped) {
                recorder.startRecording();
                if (recorder.getRecordingState() == AudioRecord.RECORDSTATE_RECORDING) {
                    nativeStarted(session.request);
                    samples = readClip(session, recorder);
                }
            }
        } catch (RuntimeException error) {
            samples = null;
        } finally {
            if (recorder != null) {
                recorder.release();
            }
        }
        short[] result = samples;
        main.post(() -> finish(session, result == null ? FAILED : OK, result));
    }

    private static short[] readClip(Capture session, AudioRecord recorder) {
        short[] samples = new short[RATE * SECONDS];
        int read = 0;
        long deadline = SystemClock.elapsedRealtime() + 9500;
        while (!session.stopped && read < samples.length && SystemClock.elapsedRealtime() < deadline) {
            int frames = recorder.read(samples, read, samples.length - read, AudioRecord.READ_NON_BLOCKING);
            if (frames < 0) {
                return null;
            }
            read += frames;
            if (frames == 0) {
                SystemClock.sleep(10);
            }
        }
        return read == samples.length && !session.stopped ? samples : null;
    }

    private void finish(Capture session, int status, short[] samples) {
        if (capture != session) {
            return;
        }
        capture = null;
        session.stopped = true;
        session.projection.stop();
        if (activeRequest == session.request) {
            activeRequest = 0;
            nativeFinished(session.request, status, samples, RATE);
        }
        stopForeground(STOP_FOREGROUND_REMOVE);
        stopSelf();
    }

    @Override
    public IBinder onBind(Intent intent) {
        return null;
    }

    @Override
    public void onDestroy() {
        if (capture != null) {
            finish(capture, CANCELLED, null);
        }
        instance = null;
        super.onDestroy();
    }

    private static final class Capture {
        final int request;
        final MediaProjection projection;
        volatile boolean stopped;

        Capture(int request, MediaProjection projection) {
            this.request = request;
            this.projection = projection;
        }
    }
}
