package com.hatdagger.trapgunner;

import android.app.Activity;
import android.content.ContentResolver;
import android.content.Intent;
import android.database.Cursor;
import android.graphics.Color;
import android.graphics.Typeface;
import android.net.Uri;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.provider.OpenableColumns;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.View;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.ScrollView;
import android.widget.TextView;

import java.io.BufferedReader;
import java.io.File;
import java.io.FileOutputStream;
import java.io.FileReader;
import java.io.IOException;
import java.io.InputStream;
import java.io.InputStreamReader;
import java.io.OutputStream;
import java.util.ArrayList;
import java.util.HashSet;
import java.util.List;
import java.util.Locale;
import java.util.Set;
import java.util.regex.Matcher;
import java.util.regex.Pattern;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;

/**
 * First screen of the app.
 *
 * 1. Unpacks the runtime data shipped in the APK (assets/payload.zip: fonts and
 *    images, the OpenBIOS image, bundled mods, game.toml ...) into the app's
 *    private files folder, which the game treats as "the folder beside the
 *    executable". Only when the APK changed.
 * 2. If that folder has no complete disc image yet (or the player chose
 *    "Change disc" from the app icon's menu), asks for one: the player picks
 *    the .cue together with its .bin tracks (or a single .chd), and the files
 *    are copied in. Nothing is uploaded anywhere.
 * 3. Starts GameActivity.
 */
public class SetupActivity extends Activity {
    private static final int REQ_PICK = 1;
    private static final Set<String> PRIMARY = setOf("cue", "chd", "iso", "car");
    private static final Set<String> DISC_FILES = setOf("cue", "bin", "img", "chd", "iso", "car", "sbi");

    private final Handler ui = new Handler(Looper.getMainLooper());
    private TextView status;
    private ProgressBar progress;
    private Button pick, start;
    private boolean busy;

    private static Set<String> setOf(String... s) {
        Set<String> out = new HashSet<>();
        for (String x : s) out.add(x);
        return out;
    }

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        buildUi();
        final boolean changeDisc = wantsDiscChange(getIntent());
        setBusy(true, "Preparing game data…");
        new Thread(() -> {
            String err = null;
            try {
                unpackPayloadIfNeeded();
            } catch (IOException e) {
                err = "Could not unpack the game data: " + e.getMessage();
            }
            final String error = err;
            ui.post(() -> {
                setBusy(false, error);
                if (error != null) return;
                if (!changeDisc && discStatus() == null) launchGame();
                else refreshStatus();
            });
        }, "tg-setup").start();
    }

    private static boolean wantsDiscChange(Intent i) {
        if (i == null) return false;
        String s = i.getStringExtra("change_disc");
        return "true".equalsIgnoreCase(s) || i.getBooleanExtra("change_disc", false);
    }

    // ---- UI -----------------------------------------------------------------
    private int dp(float v) {
        return (int) TypedValue.applyDimension(TypedValue.COMPLEX_UNIT_DIP, v, getResources().getDisplayMetrics());
    }

    private void buildUi() {
        LinearLayout col = new LinearLayout(this);
        col.setOrientation(LinearLayout.VERTICAL);
        col.setGravity(Gravity.CENTER_HORIZONTAL);
        col.setPadding(dp(32), dp(24), dp(32), dp(24));
        col.setBackgroundColor(Color.rgb(20, 22, 26));

        TextView title = new TextView(this);
        title.setText("TRAP GUNNER");
        title.setTextColor(Color.rgb(108, 203, 95));
        title.setTextSize(TypedValue.COMPLEX_UNIT_SP, 30);
        title.setTypeface(Typeface.DEFAULT_BOLD);
        title.setGravity(Gravity.CENTER);
        col.addView(title);

        TextView body = new TextView(this);
        body.setText("Pick your own Trap Gunner (USA, SLUS-00679) disc image: select the .cue file "
                + "together with all of its .bin track files in one go (or a single .chd). "
                + "The files are copied into the app's private storage; nothing leaves this device.");
        body.setTextColor(Color.rgb(210, 210, 210));
        body.setTextSize(TypedValue.COMPLEX_UNIT_SP, 15);
        body.setGravity(Gravity.CENTER);
        body.setPadding(0, dp(12), 0, dp(16));
        col.addView(body);

        pick = button("Choose disc files…", v -> openPicker());
        col.addView(pick);

        progress = new ProgressBar(this, null, android.R.attr.progressBarStyleHorizontal);
        progress.setMax(1000);
        progress.setVisibility(View.GONE);
        LinearLayout.LayoutParams pl = new LinearLayout.LayoutParams(dp(420), LinearLayout.LayoutParams.WRAP_CONTENT);
        pl.topMargin = dp(16);
        col.addView(progress, pl);

        status = new TextView(this);
        status.setTextColor(Color.rgb(230, 200, 120));
        status.setTextSize(TypedValue.COMPLEX_UNIT_SP, 15);
        status.setGravity(Gravity.CENTER);
        status.setPadding(0, dp(12), 0, dp(12));
        col.addView(status);

        start = button("Start game", v -> launchGame());
        start.setEnabled(false);
        col.addView(start);

        ScrollView sv = new ScrollView(this);
        sv.setFillViewport(true);
        sv.setBackgroundColor(Color.rgb(20, 22, 26));
        sv.addView(col);
        setContentView(sv);
        pick.requestFocus();
    }

    private Button button(String label, View.OnClickListener l) {
        Button b = new Button(this);
        b.setText(label);
        b.setAllCaps(false);
        b.setTextSize(TypedValue.COMPLEX_UNIT_SP, 17);
        b.setOnClickListener(l);
        b.setFocusable(true);
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(dp(320), LinearLayout.LayoutParams.WRAP_CONTENT);
        lp.topMargin = dp(8);
        b.setLayoutParams(lp);
        return b;
    }

    private void setBusy(boolean b, String message) {
        busy = b;
        pick.setEnabled(!b);
        start.setEnabled(!b && discStatusSafe() == null);
        progress.setVisibility(b ? View.VISIBLE : View.GONE);
        progress.setIndeterminate(b);
        if (message != null) status.setText(message);
    }

    private String discStatusSafe() {
        try { return discStatus(); } catch (RuntimeException e) { return "?"; }
    }

    private void refreshStatus() {
        String s = discStatus();
        if (s == null) {
            status.setText("Disc ready: " + primaryDisc().getName());
            status.setTextColor(Color.rgb(108, 203, 95));
            start.setEnabled(true);
            start.requestFocus();
        } else {
            status.setText(s);
            status.setTextColor(Color.rgb(230, 200, 120));
            start.setEnabled(false);
            pick.requestFocus();
        }
    }

    private void launchGame() {
        if (busy) return;
        startActivity(new Intent(this, GameActivity.class));
        finish();
    }

    // ---- runtime data ---------------------------------------------------------
    private void unpackPayloadIfNeeded() throws IOException {
        File dir = getFilesDir();
        String want = readAssetText("payload.stamp");
        File stamp = new File(dir, ".payload_stamp");
        if (want != null && want.equals(readFileText(stamp))) return;
        // The framework owns mods/bundled: replace it whole.
        deleteTree(new File(dir, "mods/bundled"));
        try (InputStream in = getAssets().open("payload.zip");
             ZipInputStream zip = new ZipInputStream(in)) {
            byte[] buf = new byte[1 << 16];
            ZipEntry e;
            String root = dir.getCanonicalPath() + File.separator;
            while ((e = zip.getNextEntry()) != null) {
                File out = new File(dir, e.getName());
                if (!out.getCanonicalPath().startsWith(root)) continue;   // no ../ escapes
                if (e.isDirectory()) { out.mkdirs(); continue; }
                File parent = out.getParentFile();
                if (parent != null) parent.mkdirs();
                try (OutputStream os = new FileOutputStream(out)) {
                    int n;
                    while ((n = zip.read(buf)) > 0) os.write(buf, 0, n);
                }
            }
        }
        if (want != null) {
            try (OutputStream os = new FileOutputStream(stamp)) { os.write(want.getBytes("UTF-8")); }
        }
    }

    private String readAssetText(String name) {
        try (InputStream in = getAssets().open(name)) {
            BufferedReader r = new BufferedReader(new InputStreamReader(in, "UTF-8"));
            StringBuilder sb = new StringBuilder();
            String line;
            while ((line = r.readLine()) != null) sb.append(line).append('\n');
            return sb.toString().trim();
        } catch (IOException e) {
            return null;
        }
    }

    private static String readFileText(File f) {
        if (!f.isFile()) return null;
        try (BufferedReader r = new BufferedReader(new FileReader(f))) {
            StringBuilder sb = new StringBuilder();
            String line;
            while ((line = r.readLine()) != null) sb.append(line).append('\n');
            return sb.toString().trim();
        } catch (IOException e) {
            return null;
        }
    }

    private static void deleteTree(File f) {
        if (f.isDirectory()) {
            File[] kids = f.listFiles();
            if (kids != null) for (File k : kids) deleteTree(k);
        }
        f.delete();
    }

    // ---- disc ---------------------------------------------------------------
    private static String ext(String name) {
        int dot = name.lastIndexOf('.');
        return dot < 0 ? "" : name.substring(dot + 1).toLowerCase(Locale.ROOT);
    }

    private File primaryDisc() {
        File[] files = getFilesDir().listFiles();
        if (files == null) return null;
        File best = null;
        for (File f : files) {
            if (!f.isFile() || !PRIMARY.contains(ext(f.getName()))) continue;
            // Prefer a .cue (multi-track dumps) over anything else.
            if (best == null || ext(f.getName()).equals("cue")) best = f;
        }
        return best;
    }

    /** null when a complete disc image is present, else what is missing. */
    private String discStatus() {
        File p = primaryDisc();
        if (p == null) return "No disc image yet.";
        if (!ext(p.getName()).equals("cue")) return null;
        List<String> missing = new ArrayList<>();
        for (String track : cueFiles(p)) if (findCaseInsensitive(track) == null) missing.add(track);
        if (missing.isEmpty()) return null;
        StringBuilder sb = new StringBuilder("Still needed from this .cue:\n");
        for (String m : missing) sb.append(m).append('\n');
        sb.append("Choose them too (you can pick several files at once).");
        return sb.toString();
    }

    private static List<String> cueFiles(File cue) {
        List<String> out = new ArrayList<>();
        Pattern q = Pattern.compile("^\\s*FILE\\s+\"([^\"]+)\"", Pattern.CASE_INSENSITIVE);
        Pattern bare = Pattern.compile("^\\s*FILE\\s+(\\S+)", Pattern.CASE_INSENSITIVE);
        try (BufferedReader r = new BufferedReader(new FileReader(cue))) {
            String line;
            while ((line = r.readLine()) != null) {
                Matcher m = q.matcher(line);
                if (m.find()) { out.add(baseName(m.group(1))); continue; }
                m = bare.matcher(line);
                if (m.find()) out.add(baseName(m.group(1)));
            }
        } catch (IOException ignored) {
        }
        return out;
    }

    private static String baseName(String p) {
        int s = Math.max(p.lastIndexOf('/'), p.lastIndexOf('\\'));
        return s >= 0 ? p.substring(s + 1) : p;
    }

    private File findCaseInsensitive(String name) {
        File exact = new File(getFilesDir(), name);
        if (exact.isFile()) return exact;
        File[] files = getFilesDir().listFiles();
        if (files != null) for (File f : files) if (f.getName().equalsIgnoreCase(name)) return f;
        return null;
    }

    private void openPicker() {
        Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT);
        i.addCategory(Intent.CATEGORY_OPENABLE);
        i.setType("*/*");
        i.putExtra(Intent.EXTRA_ALLOW_MULTIPLE, true);
        try {
            startActivityForResult(i, REQ_PICK);
        } catch (RuntimeException e) {
            status.setText("No file picker is available on this device.");
        }
    }

    @Override
    protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        super.onActivityResult(requestCode, resultCode, data);
        if (requestCode != REQ_PICK || resultCode != RESULT_OK || data == null) return;
        final List<Uri> uris = new ArrayList<>();
        if (data.getClipData() != null) {
            for (int k = 0; k < data.getClipData().getItemCount(); k++)
                uris.add(data.getClipData().getItemAt(k).getUri());
        } else if (data.getData() != null) {
            uris.add(data.getData());
        }
        if (uris.isEmpty()) return;
        importFiles(uris);
    }

    private static final class Picked {
        Uri uri; String name; long size;
    }

    private void importFiles(final List<Uri> uris) {
        setBusy(true, "Copying…");
        progress.setIndeterminate(false);
        new Thread(() -> {
            String err = null;
            try {
                ContentResolver cr = getContentResolver();
                List<Picked> picked = new ArrayList<>();
                long total = 0;
                boolean hasPrimary = false;
                for (Uri u : uris) {
                    Picked p = new Picked();
                    p.uri = u;
                    try (Cursor c = cr.query(u, new String[] { OpenableColumns.DISPLAY_NAME, OpenableColumns.SIZE }, null, null, null)) {
                        if (c != null && c.moveToFirst()) {
                            p.name = c.getString(0);
                            p.size = c.isNull(1) ? -1 : c.getLong(1);
                        }
                    }
                    if (p.name == null) p.name = baseName(u.getLastPathSegment() == null ? "disc.bin" : u.getLastPathSegment());
                    p.name = p.name.replace('/', '_').replace('\\', '_');
                    if (!DISC_FILES.contains(ext(p.name))) continue;   // ignore anything else picked
                    if (PRIMARY.contains(ext(p.name))) hasPrimary = true;
                    if (p.size > 0) total += p.size;
                    picked.add(p);
                }
                if (picked.isEmpty()) throw new IOException("none of the chosen files is a disc image (.cue/.bin/.chd/.iso)");
                if (hasPrimary) {
                    // A new disc replaces the old one: drop disc files not being re-imported.
                    Set<String> keep = new HashSet<>();
                    for (Picked p : picked) keep.add(p.name.toLowerCase(Locale.ROOT));
                    File[] files = getFilesDir().listFiles();
                    if (files != null) for (File f : files)
                        if (f.isFile() && DISC_FILES.contains(ext(f.getName())) && !keep.contains(f.getName().toLowerCase(Locale.ROOT)))
                            f.delete();
                }
                long done = 0;
                byte[] buf = new byte[1 << 20];
                for (Picked p : picked) {
                    File out = new File(getFilesDir(), p.name);
                    File part = new File(getFilesDir(), p.name + ".part");
                    try (InputStream in = cr.openInputStream(p.uri);
                         OutputStream os = new FileOutputStream(part)) {
                        if (in == null) throw new IOException("cannot open " + p.name);
                        int n;
                        while ((n = in.read(buf)) > 0) {
                            os.write(buf, 0, n);
                            done += n;
                            final long d = done, t = total;
                            final String nm = p.name;
                            ui.post(() -> {
                                if (t > 0) progress.setProgress((int) (d * 1000 / t));
                                status.setText("Copying " + nm + "…");
                            });
                        }
                    }
                    if (out.exists()) out.delete();
                    if (!part.renameTo(out)) throw new IOException("cannot store " + p.name);
                }
            } catch (IOException | SecurityException e) {
                err = "Import failed: " + e.getMessage();
            }
            final String error = err;
            ui.post(() -> {
                setBusy(false, null);
                if (error != null) { status.setText(error); return; }
                refreshStatus();
                if (discStatus() == null) launchGame();
            });
        }, "tg-import").start();
    }
}
