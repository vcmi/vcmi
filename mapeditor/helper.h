/*
 * helper.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */

#pragma once

#include <QObject>

class QDialog;
class QToolButton;

#include "../lib/filesystem/ResourcePath.h"

class CMap;
class Campaign;
class CRmgTemplate;
class IGameInfoCallback;


class CloseButtonPositioner : public QObject
{
	Q_OBJECT
public:
	CloseButtonPositioner(QDialog * parent, QToolButton * btn);

protected:
	bool eventFilter(QObject * obj, QEvent * ev) override;

private:
	void reposition();

	QDialog * dialog;
	QToolButton * closeButton;
};

namespace Helper
{
	void decorateDialog(QDialog * dialog);
	/// Shows a top-level editor window. On Android it is fullscreen and includes the display cutout area.
	void showEditorWindow(QWidget * window);
	bool getAnswerAboutUnsavedChanges(QWidget * widget, bool unsaved);

	std::unique_ptr<CMap> openMapInternal(const QString &, IGameInfoCallback *);
	std::shared_ptr<Campaign> openCampaignInternal(const QString &);
	std::map<std::string, std::shared_ptr<CRmgTemplate>> openTemplateInternal(const QString &);

	void saveCampaign(std::shared_ptr<Campaign> campaign, const QString & filename);
	void saveTemplate(std::map<std::string, std::shared_ptr<CRmgTemplate>> tpl, const QString & filename);
}
