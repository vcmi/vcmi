package eu.vcmi.vcmi.util;

import android.app.Activity;
import android.content.ContentResolver;
import android.content.Context;
import android.content.pm.PackageManager;
import android.database.Cursor;
import android.net.Uri;
import android.os.Build;
import android.provider.DocumentsContract;
import android.provider.OpenableColumns;
import android.system.Os;

import androidx.annotation.Keep;
import androidx.annotation.Nullable;
import androidx.documentfile.provider.DocumentFile;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.lang.Exception;

import java.util.ArrayDeque;
import java.util.ArrayList;
import java.util.Deque;
import java.util.List;
import java.util.Locale;
import java.util.concurrent.ConcurrentHashMap;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.atomic.AtomicLong;

import eu.vcmi.vcmi.Const;
import eu.vcmi.vcmi.Storage;

/**
 * @author F
 */
public class FileUtil
{
	private static final int BUFFER_SIZE = 256 * 1024;
	private static final int COPY_RUNNING = 0;
	private static final int COPY_SUCCEEDED = 1;
	private static final int COPY_FAILED = -1;
	private static final ExecutorService COPY_EXECUTOR = Executors.newSingleThreadExecutor();
	private static final AtomicLong NEXT_COPY_JOB_ID = new AtomicLong(1);
	private static final ConcurrentHashMap<Long, CopyJob> COPY_JOBS = new ConcurrentHashMap<>();

	private static final class CopyJob
	{
		volatile long bytesCopied;
		volatile int status = COPY_RUNNING;
		@Nullable String error;
	}

	public static boolean copyData(Uri folderToCopy, Activity activity)
	{
		File targetDir = Storage.getVcmiDataDir(activity);
		DocumentFile sourceDir = DocumentFile.fromTreeUri(activity, folderToCopy);
		return copyDirectory(targetDir, sourceDir, List.of("Data", "Maps", "Mp3"), activity);
	}

	private static boolean copyDirectory(File targetDir, DocumentFile sourceDir, @Nullable List<String> allowed, Activity activity)
	{
		if (!targetDir.exists())
		{
			targetDir.mkdir();
		}

		for (DocumentFile child : sourceDir.listFiles())
		{
			if (allowed != null)
			{
				boolean fileAllowed = false;

				for (String str : allowed)
				{
					if (str.equalsIgnoreCase(child.getName()))
					{
						fileAllowed = true;
						break;
					}
				}

				if (!fileAllowed)
					continue;
			}

			File exported = new File(targetDir, child.getName());

			if (child.isFile())
			{
				if (!exported.exists())
				{
					try
					{
						exported.createNewFile();
					}
					catch (IOException e)
					{
						Log.e(activity, "createNewFile failed: " + e);
						return false;
					}
				}

				try (
					final OutputStream targetStream = new FileOutputStream(exported, false);
					final InputStream sourceStream = activity.getContentResolver()
							.openInputStream(child.getUri()))
				{
					copyStream(sourceStream, targetStream);
				}
				catch (IOException e)
				{
					Log.e(activity, "copyStream failed: " + e);
					return false;
				}
			}

			if (child.isDirectory() && !copyDirectory(exported, child, null, activity))
			{
				return false;
			}
		}

		return true;
	}

	public static void copyStream(InputStream source, OutputStream target) throws IOException
	{
		copyStream(source, target, null);
	}

	private static void copyStream(InputStream source, OutputStream target, @Nullable CopyJob job) throws IOException
	{
		final byte[] buffer = new byte[BUFFER_SIZE];
		int read;
		while ((read = source.read(buffer)) != -1)
		{
			target.write(buffer, 0, read);
			if (job != null)
				job.bytesCopied += read;
		}
	}

	@Keep
	@SuppressWarnings(Const.JNI_METHOD_SUPPRESS)
	public static long getCopySourceSize(String sourceFileUri, Context context)
	{
		try (Cursor cursor = context.getContentResolver().query(Uri.parse(sourceFileUri), new String[] { OpenableColumns.SIZE }, null, null, null))
		{
			if (cursor != null && cursor.moveToFirst() && !cursor.isNull(0))
				return cursor.getLong(0);
		}
		catch (RuntimeException e)
		{
			Log.w("Could not read source size: " + sourceFileUri + ": " + e);
		}
		return -1;
	}

	@Keep
	@SuppressWarnings(Const.JNI_METHOD_SUPPRESS)
	@Nullable
	private static String copyFileFromUri(String sourceFileUri, String destinationFile, Context context)
	{
		return copyFileFromUri(sourceFileUri, destinationFile, context, null);
	}

	@Nullable
	private static String copyFileFromUri(String sourceFileUri, String destinationFile, Context context, @Nullable CopyJob job)
	{
		File temporary = null;
		try
		{
			final Uri sourceUri = Uri.parse(sourceFileUri);
			final File destination = new File(destinationFile).getAbsoluteFile();
			temporary = File.createTempFile("vcmi-copy-", ".part", destination.getParentFile());

			try (InputStream input = context.getContentResolver().openInputStream(sourceUri);
				 FileOutputStream output = new FileOutputStream(temporary))
			{
				if (input == null)
					throw new IOException("Could not open source file");

				copyStream(input, output, job);
				output.flush();
				output.getFD().sync();
			}

			if (temporary.length() == 0)
				throw new IOException("Empty source file");

			Os.rename(temporary.getAbsolutePath(), destination.getAbsolutePath());
			return null;
		}
		catch (Exception e)
		{
			if (temporary != null && !temporary.delete())
				Log.w("Could not remove temporary copy: " + temporary);

			Log.e("FileUtil", "copyFileFromUri failed: " + sourceFileUri + " -> " + destinationFile, e);
			return e.toString();
		}
	}

	@Keep
	@SuppressWarnings(Const.JNI_METHOD_SUPPRESS)
	public static long startCopyFileFromUri(String sourceFileUri, String destinationFile, Context context)
	{
		final long jobId = NEXT_COPY_JOB_ID.getAndIncrement();
		final CopyJob job = new CopyJob();
		COPY_JOBS.put(jobId, job);

		COPY_EXECUTOR.execute(() ->
		{
			job.error = copyFileFromUri(sourceFileUri, destinationFile, context, job);
			job.status = job.error == null ? COPY_SUCCEEDED : COPY_FAILED;
		});

		return jobId;
	}

	@Keep
	@SuppressWarnings(Const.JNI_METHOD_SUPPRESS)
	public static long getCopyBytesCopied(long jobId)
	{
		final CopyJob job = COPY_JOBS.get(jobId);
		return job != null ? job.bytesCopied : 0;
	}

	@Keep
	@SuppressWarnings(Const.JNI_METHOD_SUPPRESS)
	public static int getCopyStatus(long jobId)
	{
		final CopyJob job = COPY_JOBS.get(jobId);
		return job != null ? job.status : COPY_FAILED;
	}

	@Keep
	@SuppressWarnings(Const.JNI_METHOD_SUPPRESS)
	@Nullable
	private static String finishCopyJob(long jobId)
	{
		final CopyJob job = COPY_JOBS.remove(jobId);
		return job != null ? job.error : "Unknown copy job";
	}

	@SuppressWarnings(Const.JNI_METHOD_SUPPRESS)
	public static String getFilenameFromUri(String sourceFileUri, Context context)
	{
		String fileName = "";
		try
		{
			ContentResolver contentResolver = context.getContentResolver();
			Cursor cursor = contentResolver.query(Uri.parse(sourceFileUri), null, null, null, null);

			if (cursor != null && cursor.moveToFirst()) {
				int nameIndex = cursor.getColumnIndex(OpenableColumns.DISPLAY_NAME);
				if (nameIndex != -1) {
					fileName = cursor.getString(nameIndex);
				}
				cursor.close();
			}
		}
		catch (Exception e)
		{
			Log.e("getFilenameFromUri failed: ", e);
		}

		return fileName;
	}

	@Keep
	@Nullable
	@SuppressWarnings(Const.JNI_METHOD_SUPPRESS)
	public static String getInstallerPackageName(Context context)
	{
		if (context == null)
			return null;

		try
		{
			final PackageManager packageManager = context.getPackageManager();
			final String packageName = context.getPackageName();
			String installer = null;

			if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R)
			{
				installer = packageManager.getInstallSourceInfo(packageName).getInstallingPackageName();
			}
			else
			{
				installer = packageManager.getInstallerPackageName(packageName);
			}

			return installer;
		}
		catch (Exception e)
		{
			Log.e("FileUtil", "getInstallerPackageName failed", e);
			return null;
		}
	}


	private static final String TARGET_DATA = "Data";
	private static final String TARGET_MAPS = "Maps";
	private static final String TARGET_MP3  = "Mp3";

/**
 * Build a flat list of copy tasks for a user-selected folder
 * Storage Access Framework (SAF) — i.e. a "SAF tree" from ACTION_OPEN_DOCUMENT_TREE.
 *
 * Output lines: "<uri>\t<Target>\t<Name>", where Target is {Data, Maps, Mp3}
 * decided by file extension:
 *  - Data:  .lod .snd .vid .pak
 *  - Maps:  .h3m .tut
 *  - Mp3:   .mp3
 *
 * Heuristic: if user picked the "Data" folder and no Maps/Mp3 were found inside it,
 * also scan sibling folders ../Maps and ../Mp3 (one level up).
 */
public static String[] findFilesForCopy(String treeUriStr, Context ctx)
{
	final Uri treeUri = Uri.parse(treeUriStr);
	final DocumentFile root = DocumentFile.fromTreeUri(ctx, treeUri);
	
	if (root == null)
		return new String[0];

	final List<String> out = new ArrayList<>();
	int foundMaps = 0;
	int foundMp3  = 0;

	// 1) Traverse the selected tree, collect files by extension
	final Deque<DocumentFile> stack = new ArrayDeque<>();
	stack.push(root);

	while (!stack.isEmpty())
	{
		final DocumentFile entry = stack.pop();
		if (entry == null)
			continue;

		if (entry.isDirectory())
		{
			final DocumentFile[] children = entry.listFiles();
			if (children == null)
				continue;

			for (final DocumentFile child : children) {
				if (child != null)
					stack.push(child);
			}
			continue;
		}

		final String name = entry.getName();
		if (name == null)
			continue;

		final String lower = name.toLowerCase(Locale.ROOT);
		String target = null;

		if (lower.endsWith(".lod") || lower.endsWith(".snd") || lower.endsWith(".vid") || lower.endsWith(".pak"))
		{
			target = TARGET_DATA;
		}
		else if (lower.endsWith(".h3m") || lower.endsWith(".tut"))
		{
			target = TARGET_MAPS;
			foundMaps++;
		}
		else if (lower.endsWith(".mp3"))
		{
			target = TARGET_MP3;
			foundMp3++;
		}

		if (target != null)
			out.add(String.format(Locale.ROOT, "%s\t%s\t%s", entry.getUri().toString(), target, name));

	}

	// 2) If user picked "Data" and Maps/Mp3 were not found, also scan ../Maps and ../Mp3
	final String display = root.getName();
	if (display != null && display.equalsIgnoreCase(TARGET_DATA) && (foundMaps == 0 || foundMp3 == 0))
	{
		final DocumentFile parentRoot = tryResolveParentOfTree(ctx, treeUri);
		if (parentRoot != null)
		{
			if (foundMaps == 0)
			{
				final DocumentFile maps = findChildDirIgnoreCase(parentRoot, TARGET_MAPS);
				if (maps != null)
				{
					foundMaps += collectFilesByExt(maps, ".h3m", TARGET_MAPS, out);
					foundMaps += collectFilesByExt(maps, ".tut", TARGET_MAPS, out);
				}
			}
			if (foundMp3 == 0)
			{
				final DocumentFile mp3 = findChildDirIgnoreCase(parentRoot, TARGET_MP3);
				if (mp3 != null)
					foundMp3 += collectFilesByExt(mp3, ".mp3", TARGET_MP3, out);
			}
		}
	}

	return out.toArray(new String[0]);
}


private static int collectFilesByExt(final DocumentFile start, final String extLower, final String target, final List<String> out)
{
	int count = 0;
	final Deque<DocumentFile> stack = new ArrayDeque<>();
	stack.push(start);

	while (!stack.isEmpty())
	{
		final DocumentFile entry = stack.pop();
		if (entry == null)
			continue;

		if (entry.isDirectory())
		{
			final DocumentFile[] children = entry.listFiles();
			if (children == null)
				continue;

			for (final DocumentFile child : children)
			{
				if (child != null)
					stack.push(child);
			}
			continue;
		}

		final String name = entry.getName();
		if (name == null)
			continue;

		if (name.toLowerCase(Locale.ROOT).endsWith(extLower))
		{
			out.add(String.format(Locale.ROOT, "%s\t%s\t%s", entry.getUri().toString(), target, name));
			count++;
		}
	}
	return count;
}

@Nullable
private static DocumentFile findChildDirIgnoreCase(final DocumentFile parent, final String childName)
{
	final DocumentFile[] children = parent.listFiles();
	if (children == null)
		return null;

	for (final DocumentFile child : children)
	{
		if (child != null && child.isDirectory())
		{
			final String name = child.getName();
			if (name != null && name.equalsIgnoreCase(childName))
				return child;
		}
	}
	return null;
}

/**
 * Tries to resolve the parent folder of the current SAF tree.
 * Returns null if the tree is already at top-level (no parent).
 */
@Nullable
private static DocumentFile tryResolveParentOfTree(final Context ctx, final Uri treeUri) {
	try {
		final String treeDocId = DocumentsContract.getTreeDocumentId(treeUri);
		if (treeDocId == null)
			return null;

		final String[] parts = treeDocId.split(":", 2);
		final String type = parts.length > 0 ? parts[0] : "";
		final String rel  = parts.length > 1 ? parts[1] : "";

		final int slash = rel.lastIndexOf('/');
		if (slash < 0) {
			return null; // already at the top of the type root
		}

		final String parentRel = rel.substring(0, slash);
		final String parentDocId = type + ":" + parentRel;

		final Uri parentTree = DocumentsContract.buildTreeDocumentUri(treeUri.getAuthority(), parentDocId);

		return DocumentFile.fromTreeUri(ctx, parentTree);
	} catch (Exception e) {
		return null;
	}
}

@Keep
@SuppressWarnings(Const.JNI_METHOD_SUPPRESS)
public static String createFileInTree(String treeUriStr, String name, String mime, Context ctx)
{
	try
	{
		final Uri treeUri = Uri.parse(treeUriStr);
		final DocumentFile dir = DocumentFile.fromTreeUri(ctx, treeUri);
		if (dir == null || !dir.canWrite())
			return "";

		for (DocumentFile f : dir.listFiles())
		{
			if (f != null && f.isFile() && name.equalsIgnoreCase(f.getName()))
				return f.getUri().toString();
		}

		final DocumentFile created = dir.createFile(mime, name);
		return created != null ? created.getUri().toString() : "";
	}
	catch (Exception e)
	{
		Log.e("FileUtil", "createFileInTree failed: " + treeUriStr + " name=" + name + " mime=" + mime, e);
		return "";
	}
}

@Keep
public static boolean copyFilePathToUri(String sourcePath, String destUriStr, Context ctx)
{
    Uri destUri = Uri.parse(destUriStr);

    try (InputStream in = new FileInputStream(new File(sourcePath));
         OutputStream out = ctx.getContentResolver().openOutputStream(destUri, "wt")) // "wt" = truncate
    {
        if (out == null)
            return false;

        copyStream(in, out);
        out.flush();
        return true;
    }
    catch (Exception e)
    {
        Log.e("FileUtil", "copyFilePathToUri failed: " + sourcePath + " -> " + destUriStr, e);
        return false;
    }
}
	
}
