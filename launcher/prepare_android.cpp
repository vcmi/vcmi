/*
 * prepare_android.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"
#include "android/androidutils.h"
#include "prepare_p.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>

namespace
{
// https://gist.github.com/ssendeavour/7324701
bool copyRecursively(const QString & srcFilePath, const QString & tgtFilePath)
{
	QFileInfo srcFileInfo{srcFilePath};
	if(srcFileInfo.isDir()) {
		QDir targetDir{tgtFilePath};
		targetDir.cdUp();
		if(!targetDir.mkpath(QFileInfo{tgtFilePath}.fileName()))
			return false;
		targetDir.setPath(tgtFilePath);

		QDir sourceDir{srcFilePath};
		const auto fileNames = sourceDir.entryList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System);
		for(const auto & fileName : fileNames) {
			const auto newSrcFilePath = sourceDir.filePath(fileName);
			const auto newTgtFilePath = targetDir.filePath(fileName);
			if(!copyRecursively(newSrcFilePath, newTgtFilePath))
				return false;
		}
	} else {
		if(!QFile::copy(srcFilePath, tgtFilePath))
			return false;
	}
	return true;
}
}

namespace launcher
{
void prepareAndroid()
{
	android::initClassloader();

	const bool justLaunched = QT_ACTIVITY.getField<jboolean>("justLaunched") == JNI_TRUE;
	if(!justLaunched)
		return;

	// copy core data to internal directory
	const auto vcmiDir = QJNI_OBJECT_CLASS::callStaticObjectMethod<jstring>("eu/vcmi/vcmi/NativeMethods", "internalDataRoot").toString();
	for(auto vcmiFilesResource : {QLatin1String{"config"}, QLatin1String{"Mods"}, QLatin1String{"scripts"}})
	{
		QDir destDir = QString{"%1/%2"}.arg(vcmiDir, vcmiFilesResource);
		destDir.removeRecursively();
		copyRecursively(QString{":/%1"}.arg(vcmiFilesResource), destDir.absolutePath());
	}
}
}
