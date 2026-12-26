/*
 * innoextract.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

class Innoextract : public QObject
{
public:
	enum class InstallerType
	{
		Heroes3Complete,
		HeroesChronicles
	};

	static QString checkFileMagic(InstallerType installerType, const QString & filename, const QString & filter, const QByteArray & magic, const QString & extension, bool & openFailed);
	static QString extract(QString installer, QString outDir, std::function<void (float percent)> cb = nullptr);
	static QString getHashError(InstallerType installerType, const QString & exeFile, const QString & exeFileOriginal, const QString & binFile = {}, const QString & binFileOriginal = {});
};
