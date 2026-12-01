#include <Geode/Geode.hpp>
#include <Geode/modify/PlayLayer.hpp>
#include <Geode/utils/web.hpp>
#include <Geode/utils/async.hpp>
#include <matjson.hpp>
#include <algorithm>
#include <cctype>
#include <fstream>
#include <iterator>
#include <unordered_map>
#include <string>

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

// Renders the current scene into a JPG and returns its bytes (empty on failure)
static ByteVector takeScreenshot() {
	ByteVector out;
	auto scene = CCDirector::get()->getRunningScene();
	if (!scene) return out;

	auto size = CCDirector::get()->getWinSize();
	auto rt = CCRenderTexture::create(
		static_cast<int>(size.width), static_cast<int>(size.height)
	);
	if (!rt) return out;

	rt->begin();
	scene->visit();
	rt->end();

	auto img = rt->newCCImage(true);
	if (!img) return out;

	auto path = Mod::get()->getSaveDir() / "death.jpg";
	if (img->saveToFile(path.string().c_str(), true)) {
		std::ifstream f(path.string(), std::ios::binary);
		out.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
	}
	img->release();
	return out;
}

// photo may be empty -> then a plain text message is sent
static void sendToTelegram(std::string const& text, ByteVector const& photo) {
	auto token = Mod::get()->getSettingValue<std::string>("bot-token");
	auto chat = Mod::get()->getSettingValue<std::string>("chat-id");
	token.erase(std::remove_if(token.begin(), token.end(),
		[](unsigned char c) { return std::isspace(c); }), token.end());

	if (token.empty() || chat.empty()) {
		log::warn("TG Progress: bot token or chat id is empty");
		return;
	}

	auto req = web::WebRequest();
	std::string url = "https://api.telegram.org/bot" + token;

	if (!photo.empty()) {
		web::MultipartForm form;
		form.param("chat_id", chat);
		form.param("caption", text);
		form.file("photo", photo, "death.jpg", "image/jpeg");
		req.bodyMultipart(form);
		url += "/sendPhoto";
	} else {
		matjson::Value body;
		body["chat_id"] = chat;
		body["text"] = text;
		req.bodyJSON(body);
		url += "/sendMessage";
	}

	g_sendHolder.spawn(
		req.post(url),
		[](web::WebResponse res) {
			if (!res.ok()) {
				log::error("TG Progress: Telegram returned {}", res.code());
			}
		}
	);
}

class $modify(TgPlayLayer, PlayLayer) {
	struct Fields {
		float startPercent = 0.f;
	};

	// Remember where this attempt started (0% or the startpos percent)
	void resetLevel() {
		PlayLayer::resetLevel();
		m_fields->startPercent = this->getCurrentPercent();
	}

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
		int startPercent = static_cast<int>(m_fields->startPercent);
		if (startPercent > percent) startPercent = percent;
		text = replaceAll(text, "{start}", std::to_string(startPercent));
		text = replaceAll(text, "{percent}", std::to_string(percent));
		text = replaceAll(text, "{level}", level);

		ByteVector photo;
		if (Mod::get()->getSettingValue<bool>("send-screenshot")) {
			photo = takeScreenshot();
		}

		sendToTelegram(text, photo);
	}
}; 
