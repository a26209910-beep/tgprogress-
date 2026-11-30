#include <Geode/Geode.hpp>
#include <Geode/modify/PlayLayer.hpp>
#include <Geode/utils/web.hpp>
#include <Geode/utils/async.hpp>
#include <matjson.hpp>
#include <unordered_map>
#include <string>
#include <algorithm>
#include <cctype> 
using namespace geode::prelude;

// Global holder so the request is not cancelled when PlayLayer is destroyed
static async::TaskHolder<web::WebResponse> g_sendHolder;

// Best percent per level name for this game session
static std::unordered_map<std::string, int> g_best;

static std::string replaceAll(std::string s, std::string const& from, std::string const& to) {
	size_t pos = 0;
	while ((pos = s.find(from, pos)) != std::string::npos) {
		s.replace(pos, from.size(), to);
		pos += to.size();
	}
	return s;
}

static void sendToTelegram(std::string const& text) {
	auto token = Mod::get()->getSettingValue<std::string>("bot-token");
	auto chat = Mod::get()->getSettingValue<std::string>("chat-id");
	token.erase(std::remove_if(token.begin(), token.end(),
		[](unsigned char c) { return std::isspace(c); }), token.end()); 
	if (token.empty() || chat.empty()) {
		log::warn("TG Progress: bot token or chat id is empty");
		return;
	}

	matjson::Value body;
	body["chat_id"] = chat;
	body["text"] = text;

	auto req = web::WebRequest();
	req.bodyJSON(body);

	g_sendHolder.spawn(
		req.post("https://api.telegram.org/bot" + token + "/sendMessage"),
		[](web::WebResponse res) {
			if (!res.ok()) {
				log::error("TG Progress: Telegram returned {}", res.code());
			}
		}
	);
}

class $modify(TgPlayLayer, PlayLayer) {
	void destroyPlayer(PlayerObject* player, GameObject* obj) {
		// check BEFORE the original, because it sets m_isDead
		bool firstDeath = player == m_player1 && !m_player1->m_isDead;
		int percent = static_cast<int>(this->getCurrentPercent());

		PlayLayer::destroyPlayer(player, obj);

		if (!firstDeath) return;
		if (m_isPracticeMode || m_isTestMode) return;

		auto minPercent = static_cast<int>(Mod::get()->getSettingValue<int64_t>("min-percent"));
		if (percent < minPercent) return;

		std::string level = m_level->m_levelName;
		auto it = g_best.find(level);
		if (it != g_best.end() && percent <= it->second) return;
		g_best[level] = percent;

		std::string player_name = GJAccountManager::get()->m_username;
		if (player_name.empty()) player_name = GameManager::get()->m_playerName;

		auto text = Mod::get()->getSettingValue<std::string>("template");
		text = replaceAll(text, "{player}", player_name);
		text = replaceAll(text, "{percent}", std::to_string(percent));
		text = replaceAll(text, "{level}", level);

		sendToTelegram(text);
	}
}; 
