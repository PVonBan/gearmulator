#pragma once

#include <memory>
#include <string>

#include "patchDbPresetSource.h"
#include "pluginEditor.h"
#include "pluginProcessor.h"
#include "presetBar.h"
#include "presetBrowser.h"

#include "juceRmlUi/rmlHelper.h"
#include "jucePluginLib/skinVariables.h"

#include <variant>

#include "RmlUi/Core/Element.h"

namespace jucePluginEditorLib
{
	// The preset bar, the browser and the panel's ▲ ▼ of a TUS effect whose presets are in the patch manager (OL-3S,
	// Triplex R/D/X), the same in all of them. The skin has:
	//   presetBarHost        the bar
	//   presetBrowserHost    the browser, on the page of the browser tab
	//   _browserTab          the tab button that shows that page (the bar's grid button clicks it)
	//   pbPanelUp / Down     the panel's previous / next buttons, _wheelId the display the wheel steps over
	// Folding sets the class "folded" on the document body: the skin's RCSS makes the body as tall as the bar and the
	// front panel, which the window follows. It is kept in the skin variable "folded" of the instance, with the host
	// project, the one Triplex's own tab-click fold (triplex.lua) uses too.
	class PatchDbPresetUi
	{
	public:
		PatchDbPresetUi(Editor& _editor, const std::string& _browserTab, const std::string& _wheelId, const int _defaultZoom = 100,
			std::vector<int> _zoomSteps = {})
			: m_editor(_editor), m_browserTab(_browserTab)
		{
			m_source = std::make_unique<PatchDbPresetSource>(_editor.getProcessor());

			PresetBar::Options options;
			options.defaultZoom = _defaultZoom;
			// a skin whose smallest text falls under 10 pt at the lower steps offers only the steps above (DESIGN_GUIDE)
			if (!_zoomSteps.empty())
				options.zoomSteps = std::move(_zoomSteps);
			// as the skin's script left it on load (Triplex starts folded until it was opened once)
			const auto* root = _editor.getRmlRootElement();
			const auto* saved = _editor.getProcessor().getSkinVariables().get("folded");
			options.folded = saved ? (std::holds_alternative<int64_t>(*saved) && std::get<int64_t>(*saved) != 0)
				: (root && root->IsClassSet("folded"));
			options.onFold = [this](const bool _folded) { applyFold(_folded); };
			options.onBrowse = [this] { showBrowser(); };
			m_bar = std::make_unique<PresetBar>(_editor, *m_source, std::move(options));
			m_browser = std::make_unique<PresetBrowser>(_editor, *m_bar, *m_source);

			m_bar->addStepButton(_editor.findChild("pbPanelUp", false), -1);
			m_bar->addStepButton(_editor.findChild("pbPanelDown", false), 1);
			if (!_wheelId.empty())
				m_bar->addWheelStep(_editor.findChild(_wheelId, false));

			applyFold(m_bar->isFolded());
		}

		~PatchDbPresetUi()
		{
			// the browser and the bar use the source
			m_browser.reset();
			m_bar.reset();
			m_source.reset();
		}

		PresetBar& bar() { return *m_bar; }

	private:
		void applyFold(const bool _folded)
		{
			if (auto* root = m_editor.getRmlRootElement())
				root->SetClass("folded", _folded);
			m_editor.getProcessor().getSkinVariables().set("folded", static_cast<int64_t>(_folded ? 1 : 0),
				pluginLib::SkinVariables::Scope::Instance);
		}

		void showBrowser()
		{
			// the browser is below the panel: unfold to see it
			m_bar->setFolded(false);
			if (auto* tab = m_editor.findChild(m_browserTab, false))
				tab->Click();
		}

		Editor& m_editor;
		std::string m_browserTab;
		std::unique_ptr<PatchDbPresetSource> m_source;
		std::unique_ptr<PresetBar> m_bar;
		std::unique_ptr<PresetBrowser> m_browser;
	};
}
