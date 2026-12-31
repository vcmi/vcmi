/*
 * objectselector.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

#include "../StdInc.h"
#include "../../lib/rmg/CRmgTemplate.h"

Q_DECLARE_METATYPE(CompoundMapObjectID);

namespace Ui {
class ObjectSelector;
}

class QTableWidget;

class ObjectSelector : public QDialog
{
	Q_OBJECT

public:
	explicit ObjectSelector(QWidget * parent, ObjectConfig & obj);
	~ObjectSelector() override;

	static void showObjectSelector(QWidget * parent, ObjectConfig & obj);

private slots:
	void on_buttonBoxResult_accepted();
    void on_buttonBoxResult_rejected();

private:
	std::unique_ptr<Ui::ObjectSelector> ui;

	ObjectConfig & obj;
	
	std::map<CompoundMapObjectID, QString> advObjects;
	std::map<CompoundMapObjectID, QString> getAdventureMapItems();

	/// Puts a searchable combo box over every adventure map object, with `selected` chosen, in a cell of `table`
	void setObjectComboCell(QTableWidget * table, int row, int column, const CompoundMapObjectID & selected) const;
	/// Puts a Delete button that removes its own row in a cell of `table`
	void setDeleteButtonCell(QTableWidget * table, int row, int column);

	void fillBannedObjectCategories();
	void getBannedObjectCategories();
	void fillBannedObjects();
	void getBannedObjects();
	void fillCustomObjects();
	void getCustomObjects();
	void fillRequiredObjects();
	void getRequiredObjects();
};
