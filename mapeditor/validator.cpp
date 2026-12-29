/*
 * validator.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */

#include "StdInc.h"
#include "validator.h"
#include "helper.h"
#include "mapcontroller.h"
#include "ui_validator.h"
#include "../lib/entities/hero/CHero.h"
#include "../lib/mapping/CMap.h"
#include "../lib/mapObjects/MapObjects.h"
#include "../lib/modding/CModHandler.h"
#include "../lib/modding/ModDescription.h"

#include <vcmi/spells/Spell.h>

#include "../lib/json/JsonKeyExtractor.h"
#include "translator.h"

Validator::Validator(const CMap * map, QWidget *parent) :
	QDialog(parent),
	ui(new Ui::Validator)
{
	ui->setupUi(this);

	screenGeometry = QApplication::primaryScreen()->availableGeometry();

	Helper::decorateDialog(this);

	showValidationResults(map);
}

Validator::~Validator()
{
	delete ui;
}

std::set<Validator::Issue> Validator::validate(const CMap * map)
{
	std::set<Validator::Issue> issues;

	if(!map)
	{
		issues.insert({ tr("Map is not loaded"), true });
		return issues;
	}

	try
	{
		//check player settings
		int hplayers = 0;
		int cplayers = 0;
		std::map<PlayerColor, int> amountOfTowns;
		std::map<PlayerColor, int> amountOfHeroes;

		for(int i = 0; i < map->players.size(); ++i)
		{
			auto & p = map->players[i];
			if (p.canAnyonePlay())
				amountOfTowns[PlayerColor(i)] = 0;
			if(p.canComputerPlay)
				++cplayers;
			if(p.canHumanPlay)
				++hplayers;
			if(p.allowedFactions.empty())
				issues.insert({ tr("No factions allowed for player %1").arg(i), true });
		}
		if(hplayers + cplayers == 0)
			issues.insert({ tr("No players allowed to play this map"), true });
		if(hplayers + cplayers == 1)
			issues.insert({ tr("Map is allowed for one player and cannot be started"), true });
		if(!hplayers)
			issues.insert({ tr("No human players allowed to play this map"), true });

		std::set<const CHero * > allHeroesOnMap; //used to find hero duplicated

		const auto checkGrail = [map, &issues](const int3 & pos)
		{
			if(!map->canEverDigAt(pos))
				issues.emplace(tr("Grail at %1 can never be dug up: tile is blocked or has unsuitable terrain").arg(QString::fromStdString(pos.toString())), false);
		};

		// position of the Grail in loaded map, where it is not an object. With radius set, game picks a valid tile nearby
		if(map->grailPos.isValid() && map->grailRadius == 0)
			checkGrail(map->grailPos);

		//checking all objects in the map
		for(auto o : map->objects)
		{
			if(!o)
				continue;

			if(o->isVisitable() && !map->isInTheMap(o->visitablePos()))
				issues.emplace(tr("Object's %1 visitable position %2 is outside of the map bounds")
					.arg(o->instanceName.c_str())
					.arg(QString::fromStdString(o->visitablePos().toString())), false);

			if(o->ID == Obj::GRAIL)
				checkGrail(o->visitablePos());

			//owners for objects
			if(o->getOwner() == PlayerColor::UNFLAGGABLE)
			{
				if(o->asOwnable())
				{
					issues.insert({ tr("Ownable object %1 is UNFLAGGABLE but must have NEUTRAL or player owner").arg(o->instanceName.c_str()), true });
				}
			}
			if(o->getOwner() != PlayerColor::NEUTRAL && o->getOwner().getNum() < map->players.size())
			{
				if(!map->players[o->getOwner().getNum()].canAnyonePlay())
					issues.insert({ tr("Object %1 is assigned to non-playable player %2").arg(o->instanceName.c_str(), o->getOwner().toString().c_str()), true });
			}
			//count towns
			if(auto * ins = dynamic_cast<CGTownInstance *>(o.get()))
			{
					++amountOfTowns[ins->getOwner()];

					if(ins->getOwner().isValidPlayer())
					{
						const auto & playerInfo = map->players.at(ins->getOwner().getNum());
						const auto * heroInTown = map->getHeroAtTownEntrance(*ins);
						if(heroInTown && playerInfo.hasMainTown && playerInfo.generateHeroAtMainTown && playerInfo.posOfMainTown == ins->pos)
							issues.insert({ tr("Hero %1 is placed in main town of player %2, which is set to generate hero at main town. Starting hero will not be generated").arg(heroInTown->instanceName.c_str(), ins->getOwner().toString().c_str()), false });
					}
			}
			//checking and counting heroes and prisons
			if(auto * ins = dynamic_cast<CGHeroInstance *>(o.get()))
			{
				if(ins->ID == Obj::PRISON)
				{
					if(ins->getOwner() != PlayerColor::NEUTRAL)
						issues.insert({ tr("Prison %1 must be a NEUTRAL").arg(ins->instanceName.c_str()), true });
				}
				else
				{
					if(ins->getOwner() == PlayerColor::NEUTRAL)
						issues.insert({ tr("Hero %1 must have an owner").arg(ins->instanceName.c_str()), true });

					++amountOfHeroes[ins->getOwner()];
				}
				if(ins->getHeroTypeID().hasValue())
				{
					if(map->allowedHeroes.count(ins->getHeroTypeID()) == 0)
						issues.insert({ tr("Hero %1 is prohibited by map settings").arg(ins->getHeroType()->getNameTranslated().c_str()), false });

					if(!allHeroesOnMap.insert(ins->getHeroType()).second)
						issues.insert({ tr("Hero %1 has duplicate on map").arg(ins->getHeroType()->getNameTranslated().c_str()), false });
				}
				else if(ins->ID != Obj::RANDOM_HERO)
					issues.insert({ tr("Hero %1 has an empty type and must be removed").arg(ins->instanceName.c_str()), true });
			}

			//checking for arts
			if(auto * ins = dynamic_cast<CGArtifact *>(o.get()))
			{
				if(ins->ID == Obj::SPELL_SCROLL)
				{
					if (ins->getArtifactInstance())
					{
						if (map->allowedSpells.count(ins->getArtifactInstance()->getScrollSpellID()) == 0)
							issues.insert({ tr("Spell scroll %1 is prohibited by map settings").arg(ins->getArtifactInstance()->getScrollSpellID().toEntity(LIBRARY->spells())->getNameTranslated().c_str()), false });
					}
					else
						issues.insert({ tr("Spell scroll %1 doesn't have instance assigned and must be removed").arg(ins->instanceName.c_str()), true });
				}
				else
				{
					if(ins->ID == Obj::ARTIFACT && map->allowedArtifact.count(ins->getArtifactType()) == 0)
					{
						issues.insert({ tr("Artifact %1 is prohibited by map settings").arg(ins->getObjectName().toString(&Translator::instance()).c_str()), false });
					}
				}
			}
			if(o->ID == MapObjectID::WITCH_HUT)
			{
				PresetState presetState = validatePreset(map, o, "secondarySkill", "gainedSkill", map->allowedAbilities);
				if(presetState == INVALID)
				{
					issues.emplace(tr("A witch hut at x: %1 y: %2 on %3 layer holds an invalid reward.")
						.arg(o->pos.x).arg(o->pos.y).arg(o->pos.z), true);
				}
				if(presetState == ILLEGAL)
				{
					issues.emplace(tr("A witch hut at x: %1 y: %2 on %3 cannot be validated by the editor.")
						.arg(o->pos.x).arg(o->pos.y).arg(o->pos.z), false);
				}
			}
			if(o->ID == MapObjectID::SCHOLAR)
			{
				std::pair<PresetState, PresetState> presetStates = {
					validatePreset(map, o, "secondarySkill", "gainedSkill", map->allowedAbilities),
					validatePreset(map, o, "spell", "gainedSpell", map->allowedSpells)

				};
				if(presetStates.first == INVALID || presetStates.second == INVALID)
				{
					issues.emplace(tr("A scholar at x: %1 y: %2 on layer %3 holds an invalid reward.")
						.arg(o->pos.x).arg(o->pos.y).arg(o->pos.z), true);
				}
				if(presetStates.first == OVERWRITES_MAP_SETTINGS || presetStates.second == OVERWRITES_MAP_SETTINGS)
				{
					issues.emplace(
						tr("A scholar at x: %1 y: %2 on layer %3 grants a reward prohibited by map setting. Is it intentional?")
							.arg(o->pos.x).arg(o->pos.y).arg(o->pos.z), false);
				}
				if(presetStates.first == ILLEGAL || presetStates.second == ILLEGAL)
				{
					issues.emplace(
						tr("A scholar at x: %1 y: %2 on layer %3 cannot be validated by the editor.")
							.arg(o->pos.x).arg(o->pos.y).arg(o->pos.z), false
					);
				}
			}
			static constexpr std::array shrines{MapObjectID::SHRINE_OF_MAGIC_GESTURE, MapObjectID::SHRINE_OF_MAGIC_INCANTATION, MapObjectID::SHRINE_OF_MAGIC_THOUGHT};
			if(vstd::contains(shrines, o->ID))
			{
				PresetState ps = validatePreset(map, o, "spell", "gainedSpell", map->allowedSpells);
				if(ps == INVALID)
				{
					issues.emplace(tr("A shrine at x: %1 y: %2 on layer %3 holds an invalid spell.")
						.arg(o->pos.x).arg(o->pos.y).arg(o->pos.z), true);
				}
				if(ps == OVERWRITES_MAP_SETTINGS)
				{
					issues.emplace(
						tr("A shrine at x: %1 y: %2 on layer %3 grants a spell prohibited by map setting. Is it intentional?")
							.arg(o->pos.x).arg(o->pos.y).arg(o->pos.z), false);
				}
			}
		}

		//verification of starting towns
		for (const auto & [player, counter] : amountOfTowns)
		{
			if (counter == 0)
			{
				// FIXME: heroesNames are empty even though heroes are on the map
				// if(map->players[playerTCounter.first].heroesNames.empty())
				if(amountOfHeroes.count(player) == 0)
					issues.insert({ tr("Player %1 has no towns and heroes assigned").arg(player + 1), true });
				else
					issues.insert({ tr("Player %1 doesn't have any starting town").arg(player + 1), false });
			}
		}

		//verification of map name and description
		if(map->name.empty())
			issues.insert({ tr("Map name is not specified"), false });
		if(map->description.empty())
			issues.insert({ tr("Map description is not specified"), false });

		//verification for mods
		for(auto & mod : MapController::modAssessmentMap(*map))
		{
			if(!map->mods.count(mod.first))
				issues.insert({ MapController::modMissingMessage(mod.second), true });
		}

		for(const auto & event : map->triggeredEvents)
		{
			auto conditionValidator = [map, &issues, &event](const EventCondition & condition) -> EventExpression::Variant
			{
				if(const auto * placeholder = map->isHeroPlaceholderObjective(condition))
				{
					const auto conditionName =
						event.effect.type == EventEffect::VICTORY ?
							Validator::tr("defeat a specific hero") :
							Validator::tr("lose a specific hero");
					const QString placeholderName = placeholder->heroType.has_value() ?
						QString::fromStdString(placeholder->heroType->toHeroType()->getNameTranslated()) :
						Validator::tr("hero placeholder");
					issues.emplace(
						Validator::tr("Triggered event '%1' uses %2 condition targeting %3 at %4. This setup is unusual and should be avoided; map will stay playable, but the condition remains unresolved unless placeholder replacement is supported.")
							.arg(event.identifier.c_str(), conditionName, placeholderName, QString::fromStdString(condition.position.toString())),
						false);
				}

				return condition;
			};

			event.trigger.morph(conditionValidator);
		}
	}
	catch(const std::exception & e)
	{
		issues.insert({ tr("Exception occurs during validation: %1").arg(e.what()), true });
	}
	catch(...)
	{
		issues.insert({ tr("Unknown exception occurs during validation"), true });
	}

	return issues;
}

template<typename IdentifierType>
Validator::PresetState Validator::validatePreset(
	const CMap * map,
	const std::shared_ptr<CGObjectInstance> & object,
	const std::string & category,
	const std::string & name,
	const std::set<IdentifierType> & allowed
)
{
	JsonKeyExtractor keyExtractor(map->cb);
	const auto * rewardable = dynamic_cast<CRewardableObject *>(object.get());
	if(!rewardable)
		return ILLEGAL;
	JsonNode presetNode = rewardable->configuration.getPresetVariable(category, name);
	if(presetNode.isNull()) //object is default configured
		return VALID;
	auto preset = keyExtractor.filterKeys(presetNode, allowed);
	preset.erase(-1); // remove invalid values
	if(preset.empty())
		return INVALID;
	if(keyExtractor.canOverwriteMapSettings(presetNode))
	{
		if(!std::includes(allowed.begin(), allowed.end(), preset.begin(), preset.end()))
			return OVERWRITES_MAP_SETTINGS;
	}
	return VALID;
}

void Validator::showValidationResults(const CMap * map)
{
	show();
	setAttribute(Qt::WA_DeleteOnClose);
	ui->listWidget->setItemDelegate(new ValidatorItemDelegate(ui->listWidget));

	for(auto const & issue : Validator::validate(map))
	{
		auto * item = new QListWidgetItem(QIcon(issue.critical ? ":/icons/mapeditor-mod-delete.png" : ":/icons/dialog-warning.png"),
			issue.message, ui->listWidget);

		ui->listWidget->addItem(item);
	}

	if(ui->listWidget->count() == 0)
	{
		QPixmap greenTick(":/icons/mapeditor-mod-enabled.png");
		QString validMessage = tr("The map is valid and has no issues.");
		auto * item = new QListWidgetItem(QIcon(greenTick), validMessage, ui->listWidget);
		ui->listWidget->addItem(item);
	}

	ui->listWidget->updateGeometry();

	adjustWindowSize();
}

void Validator::adjustWindowSize()
{
	const int minWidth = 350;
	const int minHeight = 50;
	const int padding = 30;		// reserved space for eventual scrollbars
	const int screenMarginVertical = 300;
	const int screenMarginHorizontal = 350;

	int contentHeight = minHeight;
	int contentWidth = minWidth;

	QStyleOptionViewItem option;
	option.initFrom(ui->listWidget);

	int listWidgetWidth = ui->listWidget->viewport()->width();

	for(int i = 0; i < ui->listWidget->count(); ++i)
	{
		option.rect = QRect(0, 0, listWidgetWidth, 0);
		auto itemSize = ui->listWidget->itemDelegate()->sizeHint(option, ui->listWidget->model()->index(i, 0));
		contentHeight += itemSize.height();
		contentWidth = qMax(contentWidth, itemSize.width());
	}

	int screenWidth = screenGeometry.width();
	int screenHeight = screenGeometry.height();

	int finalWidth = qMin(contentWidth + padding, screenWidth - screenMarginHorizontal);
	int finalHeight = qMin(contentHeight + padding, screenHeight - screenMarginVertical);

	QWidget * parentWidget = ui->listWidget->parentWidget();
	if(parentWidget)
	{
		parentWidget->setMinimumWidth(finalWidth + padding);
		parentWidget->setMinimumHeight(finalHeight + padding);
	}

	ui->listWidget->resize(finalWidth, finalHeight);

	move((screenWidth - finalWidth) / 2, (screenHeight - finalHeight) / 2);
}

void ValidatorItemDelegate::paint(QPainter * painter, const QStyleOptionViewItem & option, const QModelIndex & index) const
{
	painter->save();

	QStyleOptionViewItem opt(option);
	QFontMetrics metrics(option.fontMetrics);
	initStyleOption(&opt, index);

	const QRect iconRect = option.rect.adjusted(iconPadding, iconPadding, 0, 0);

	const QRect textRect = option.rect.adjusted(offsetForIcon, 0, -textPaddingRight, 0);

	if(!opt.icon.isNull())
	{
		opt.icon.paint(painter, iconRect, Qt::AlignTop | Qt::AlignLeft);
	}

	QTextOption textOption;

	int textWidth = metrics.horizontalAdvance(opt.text);
	if(textWidth + offsetForIcon + textPaddingRight > screenGeometry.width() - screenMargin)
	{
		textOption.setWrapMode(QTextOption::WordWrap);
	}

	painter->drawText(textRect, opt.text, textOption);

	painter->restore();
}

QSize ValidatorItemDelegate::sizeHint(const QStyleOptionViewItem & option, const QModelIndex & index) const
{
	QFontMetrics metrics(option.fontMetrics);
	QString text = index.data(Qt::DisplayRole).toString();
	QStringList lines = text.split('\n');
	int textWidth = minItemWidth;
	int requiredHeight = 0;
	for(auto line : lines)
		textWidth = std::max(metrics.horizontalAdvance(line), textWidth);

	requiredHeight = qMax(requiredHeight, lines.size() * metrics.height());

	int finalWidth = qMax(textWidth + offsetForIcon, minItemWidth);
	finalWidth = qMin(finalWidth, screenGeometry.width() - screenMargin - offsetForIcon);

	QRect textBoundingRect = metrics.boundingRect(QRect(0, 0, finalWidth, 0),
		Qt::TextWordWrap, text);

	int finalHeight = qMax(textBoundingRect.height() + itemPaddingBottom, requiredHeight);

	return QSize(finalWidth, finalHeight);
}
