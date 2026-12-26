package eu.vcmi.vcmi.util;

import android.app.Activity;
import android.os.Build;

import org.libsdl.app.SDL;

import eu.vcmi.vcmi.NativeMethods;

/**
 * @author F
 */
public final class LibsLoader
{
    public static final String CLIENT_LIB = "vcmilauncher_"
        + Build.SUPPORTED_ABIS[0];

    // not used in single-process build
    public static void loadServerLibs()
    {
        System.loadLibrary("vcmiserver");
        NativeMethods.initClassloader();
    }
}
