/*
 * factionselector.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */

#include "StdInc.h"
#include "../helper.h"

#include "factionselector.h"
#include "ui_factionselector.h"

#include "../../lib/GameLibrary.h"
#include "../../lib/entities/faction/CTownHandler.h"

FactionSelector::FactionSelector(QWidget * parent, std::set<FactionID> & factions) :
	QDialog(parent),
	ui(std::make_unique<Ui::FactionSelector>()),
	factionsSelected(factions)
{
	ui->setupUi(this);
	Helper::decorateDialog(this);
	setWindowTitle(tr("Faction Selector"));
	
	setWindowModality(Qt::ApplicationModal);

	for(auto const & objectPtr : LIBRARY->townh->getObjects())
	{
		auto * item = new QListWidgetItem(QString::fromStdString(objectPtr->getNameTranslated()));
		item->setData(Qt::UserRole, QVariant::fromValue(objectPtr->getIndex()));
		item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
		item->setCheckState(factions.count(objectPtr->getId()) ? Qt::Checked : Qt::Unchecked);
		ui->listWidgetFactions->addItem(item);
	}

}

FactionSelector::~FactionSelector() = default;

void FactionSelector::showFactionSelector(QWidget * parent, std::set<FactionID> & factions)
{
	FactionSelector dialog(parent, factions);
	dialog.exec();
}

void FactionSelector::on_buttonBoxResult_accepted()
{
	factionsSelected.clear();
	for(int i = 0; i < ui->listWidgetFactions->count(); ++i)
	{
		auto * item = ui->listWidgetFactions->item(i);
		if(item->checkState() == Qt::Checked)
			factionsSelected.insert(FactionID(item->data(Qt::UserRole).toInt()));
	}

	accept();
}

void FactionSelector::on_buttonBoxResult_rejected()
{
	reject();
}
