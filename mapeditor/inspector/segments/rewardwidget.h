/*
 * rewardwidget.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once
#include "StdInc.h"
#include "lib/mapObjects/CRewardableObject.h"
#include <QWidget>
#include "lib/rewardable/Reward.h"

namespace Ui {
class RewardWidget;
}

class MapController;

class RewardWidget : public QWidget
{
	Q_OBJECT

public:

	explicit RewardWidget(MapController & controller, ObjectInstanceID id, QWidget *parent);
	~RewardWidget();

	void loadReward(Rewardable::Reward * reward);
	void commit();
	void clearData();
	void disableRemoveObjectOption();
	bool isRewardLoaded() const;

private slots:

	void on_creatureAdd_clicked();

	void on_creatureRemove_clicked();

	void on_castSpellCheck_toggled(bool checked);
	void on_bonusAdd_clicked();
	void on_bonusRemove_clicked();
	void on_removedObjectAdd_clicked();
	void on_removedObjectRemove_clicked();
	void onRemovedObjectPicked(const CGObjectInstance * obj);

private:

	void onCreatureAdd(QTableWidget * listWidget, QComboBox * comboWidget, QSpinBox * spinWidget);
	void showData(Rewardable::Reward * reward);
	void printRewardInformation();
	void addRemovedObject(const CGObjectInstance * obj);

	Ui::RewardWidget *ui;
	ObjectInstanceID id;
	Rewardable::Reward * reward = nullptr;
	MapController & controller;
	CMap & map;
};