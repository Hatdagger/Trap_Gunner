package com.hatdagger.trapgunner;

import android.content.Context;
import android.net.wifi.WifiManager;
import android.os.Bundle;

import org.libsdl.app.SDLActivity;

/**
 * The game itself: SDL's activity running libmain.so (the recompiled game and
 * its launcher menu). main() is android/src/tg_android_main.c, which hands the
 * runtime this app's private files folder as its home — the folder
 * SetupActivity has filled with the runtime data and the disc image.
 */
public class GameActivity extends SDLActivity {
    private WifiManager.MulticastLock lanLock;

    @Override
    protected String[] getLibraries() {
        return new String[] { "SDL3", "main" };
    }

    @Override
    protected String getMainFunction() {
        // The runtime is built with SDL_MAIN_HANDLED: its entry point is a
        // plain main(), not SDL_main.
        return "main";
    }

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        // LAN netplay finds rooms by broadcast; Android drops those packets
        // for apps that do not hold a multicast lock.
        try {
            WifiManager wifi = (WifiManager) getApplicationContext().getSystemService(Context.WIFI_SERVICE);
            if (wifi != null) {
                lanLock = wifi.createMulticastLock("TrapGunnerLan");
                lanLock.setReferenceCounted(false);
                lanLock.acquire();
            }
        } catch (RuntimeException ignored) {
            lanLock = null;
        }
    }

    @Override
    protected void onDestroy() {
        if (lanLock != null && lanLock.isHeld()) lanLock.release();
        super.onDestroy();
    }
}
