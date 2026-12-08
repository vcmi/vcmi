/*
 * CTrueTypeFont.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

#include "render/IFont.h"

#include <SDL3_ttf/SDL_ttf.h>

class JsonNode;

class CBitmapFont;

class CTrueTypeFont final : public IFont
{
	using FontData = std::pair<std::unique_ptr<ui8[]>, ui64>;
	const std::shared_ptr<const FontData> data;

	const std::unique_ptr<TTF_Font, void (*)(TTF_Font*)> font;
	const bool blended;
	const bool outline;
	const bool dropShadow;

	/// decided from the first glyph rendered
	mutable std::optional<bool> colorGlyphs;

	std::shared_ptr<const FontData> loadData(const JsonNode & config);
	TTF_Font * loadFont(const JsonNode & config);
	int getPointSize(const JsonNode & config) const;
	int getFontStyle(const JsonNode & config) const;

	/// colored glyphs keep their own colors and ignore the requested one
	bool hasColorGlyphs(std::string_view text) const;

	void renderText(SDL_Surface * surface, const std::string & data, const ColorRGBA & color, const Point & pos) const override;
	void renderTextImpl(SDL_Surface * surface, const std::string & data, const ColorRGBA & color, const Point & pos) const;
	size_t getFontAscentScaled() const override;
public:
	CTrueTypeFont(const JsonNode & fontConfig);
	~CTrueTypeFont();

	bool canRepresentCharacter(const char * data) const override;

	size_t getLineHeightScaled() const override;
	size_t getGlyphWidthScaled(const char * data) const override;
	size_t getStringWidthScaled(std::string_view data) const override;
};
