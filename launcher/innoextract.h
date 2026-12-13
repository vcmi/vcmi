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
	enum class InstallerType
	{
		Heroes3Complete,
		HeroesChronicles
	};

	static QString getHashError(QString exeFile, QString binFile, QString exeFileOriginal, QString binFileOriginal, InstallerType installerType);

public:
	static QString extract(QString installer, QString outDir, std::function<void (float percent)> cb = nullptr);
	static QString getHashError(QString exeFile, QString binFile, QString exeFileOriginal, QString binFileOriginal);
	static QString getChroniclesHashError(QString exeFile, QString exeFileOriginal);
};
