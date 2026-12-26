/*
 * objectbrowser.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */

#pragma once

#include <QSortFilterProxyModel>
#include "../lib/GameConstants.h"


class ObjectBrowserProxyModel : public QSortFilterProxyModel
{
public:
	explicit ObjectBrowserProxyModel(QObject *parent = nullptr);
	
	Qt::ItemFlags flags(const QModelIndex &index) const override;
		
	QMimeData * mimeData(const QModelIndexList & indexes) const override;

	TerrainId terrain;
	QString filter;
	QString category;
	QString mod;

protected:
	bool filterAcceptsRow(int source_row, const QModelIndex & source_parent) const override;
	bool filterAcceptsRowText(int source_row, const QModelIndex &source_parent) const;
	bool lessThan(const QModelIndex & left, const QModelIndex & right) const override;
};

//Qt 6.12+ hands QDrag over to Android, which takes the input away from the editor and breaks dragging, especially with a pen.
//Objects are dragged only inside of the editor, so send drag events directly instead
#if defined(VCMI_ANDROID) && QT_VERSION >= QT_VERSION_CHECK(6, 12, 0)
#	define EDITOR_INTERNAL_DRAG
#endif

class ObjectBrowser : public QListView
{
public:
	ObjectBrowser(QWidget * parent);

	void setGridMode(bool grid);
	void setGridIconSize(int size);
	int gridIconSize() const;
	
protected:
	void startDrag(Qt::DropActions supportedActions) override;
#ifdef EDITOR_INTERNAL_DRAG
	void mouseMoveEvent(QMouseEvent * event) override;
	void mouseReleaseEvent(QMouseEvent * event) override;
#endif

private:
	int iconSizeInGrid = 64;

#ifdef EDITOR_INTERNAL_DRAG
	void sendDragEvents(const QMouseEvent * event);

	std::unique_ptr<QMimeData> draggedData;
	QPointer<QWidget> dragTarget;
#endif
};

class ObjectCategoryList : public QListWidget
{
public:
	ObjectCategoryList(QWidget * parent);

	void fitHeight();

protected:
	void resizeEvent(QResizeEvent * event) override;
};
