/*
 * mineselector.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */

#include "StdInc.h"
#include "../helper.h"

#include "mineselector.h"
#include "ui_mineselector.h"

#include "../../lib/GameLibrary.h"
#include "../../lib/texts/CGeneralTextHandler.h"
#include "../../lib/texts/MetaString.h"
#include "../../lib/entities/ResourceTypeHandler.h"

auto resourcesToShow = std::vector<EGameResID>{EGameResID::GOLD, EGameResID::WOOD, EGameResID::MERCURY, EGameResID::ORE, EGameResID::SULFUR, EGameResID::CRYSTAL, EGameResID::GEMS}; //todo: configurable resource support

MineSelector::MineSelector(QWidget * parent, std::map<GameResID, ui16> & mines) :
	QDialog(parent),
	ui(std::make_unique<Ui::MineSelector>()),
	minesSelected(mines)
{
	ui->setupUi(this);
	Helper::decorateDialog(this);
	setWindowTitle(tr("Mine Selector"));
	
	setWindowModality(Qt::ApplicationModal);

	ui->tableWidgetMines->setColumnCount(2);
	ui->tableWidgetMines->setRowCount(resourcesToShow.size());
	ui->tableWidgetMines->setHorizontalHeaderLabels({tr("Resource"), tr("Mines")});
	for (int row = 0; row < resourcesToShow.size(); ++row)
	{
		auto name = resourcesToShow[row].toResource()->getNameTranslated();
		auto label = new QLabel(QString::fromStdString(name));
		label->setAlignment(Qt::AlignCenter);
		ui->tableWidgetMines->setCellWidget(row, 0, label);

		auto spinBox = new QSpinBox();
		spinBox->setRange(0, 100);
		spinBox->setValue(mines[resourcesToShow[row]]);
		ui->tableWidgetMines->setCellWidget(row, 1, spinBox);
	}
	ui->tableWidgetMines->resizeColumnsToContents();

}

MineSelector::~MineSelector() = default;

void MineSelector::showMineSelector(QWidget * parent, std::map<GameResID, ui16> & mines)
{
	MineSelector dialog(parent, mines);
	dialog.exec();
}

void MineSelector::on_buttonBoxResult_accepted()
{
	for (int row = 0; row < resourcesToShow.size(); ++row)
		minesSelected[resourcesToShow[row]] = static_cast<QSpinBox *>(ui->tableWidgetMines->cellWidget(row, 1))->value();

	accept();
}

void MineSelector::on_buttonBoxResult_rejected()
{
	reject();
}
