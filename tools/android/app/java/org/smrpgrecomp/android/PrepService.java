// While the setup screen (MainActivity) copies the game's files or builds the game code: a foreground service, so
// Android keeps the app running if the player leaves it for those minutes, and a partial wake lock, so the processor
// keeps working with the screen off. Its notification brings the app back.
package org.smrpgrecomp.android;

import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.app.Service;
import android.content.Context;
import android.content.Intent;
import android.content.pm.ServiceInfo;
import android.os.IBinder;
import android.os.PowerManager;
import android.util.Log;

public class PrepService extends Service {
    private static final String CHANNEL = "prep";
    private static final int ID = 1;
    private PowerManager.WakeLock lock;

    static void start(Context c) {
        try {
            c.startForegroundService(new Intent(c, PrepService.class));
        } catch (Exception e) {  // (without it the work still goes on while the app is in front)
            Log.w("SMRPG", "prep service: " + e);
        }
    }

    static void stop(Context c) {
        c.stopService(new Intent(c, PrepService.class));
    }

    @Override
    public void onCreate() {
        super.onCreate();
        NotificationManager nm = getSystemService(NotificationManager.class);
        nm.createNotificationChannel(new NotificationChannel(CHANNEL, MainActivity.t("Preparing the game", "Preparando el juego"),
                                                             NotificationManager.IMPORTANCE_LOW));
        Intent open = new Intent(this, MainActivity.class);
        Notification n = new Notification.Builder(this, CHANNEL)
            .setSmallIcon(android.R.drawable.stat_sys_download)
            .setContentTitle("SMRPG Recomp")
            .setContentText(MainActivity.t("Preparing the game…", "Preparando el juego…"))
            .setOngoing(true)
            .setContentIntent(PendingIntent.getActivity(this, 0, open, PendingIntent.FLAG_IMMUTABLE))
            .build();
        try {
            startForeground(ID, n, ServiceInfo.FOREGROUND_SERVICE_TYPE_DATA_SYNC);
        } catch (Exception e) {
            Log.w("SMRPG", "prep service in the foreground: " + e);
        }
        lock = getSystemService(PowerManager.class).newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, "smrpg:prep");
        lock.acquire(6 * 3600 * 1000L);  // (at most: a stuck build doesn't keep the device awake for ever)
    }

    @Override
    public int onStartCommand(Intent intent, int flags, int startId) {
        return START_NOT_STICKY;
    }

    // (Android 15 and later: a data sync service's daily time is up)
    @Override
    public void onTimeout(int startId, int fgsType) {
        stopSelf();
    }

    @Override
    public void onDestroy() {
        if (lock != null && lock.isHeld()) lock.release();
        stopForeground(STOP_FOREGROUND_REMOVE);
        super.onDestroy();
    }

    @Override
    public IBinder onBind(Intent intent) {
        return null;
    }
}
