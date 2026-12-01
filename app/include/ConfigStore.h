// ConfigStore.h — Load/save configuration (rules + settings) to JSON.
//
// Config path resolution:
//   Windows:     %APPDATA%/OmniPresence/OmniPresence/config.json  (org + app name)
//   Other/dev:   config/omnipresence.json  (relative to working directory)
#pragma once

#include "Rule.h"
#include "RuleEngine.h"       // IdleConfig
#include "CustomOverride.h"   // CustomOverrideConfig
#include <QObject>
#include <QString>
#include <QStringList>
#include <QMap>

namespace OmniPresence {

/// OmniPresence's own Discord application (public client ID, not a secret).
/// Used whenever the config holds no usable ID, so a fresh install can press
/// "Connect to Discord" without editing any file.
inline const QString kDefaultDiscordAppId = QStringLiteral("1517890711218028544");

/// Application-wide settings (non-rule).
struct AppSettings {
    QString discordAppId{kDefaultDiscordAppId};
    bool    privacyMode{false};
    bool    startWithWindows{false};
    quint16 contextServerPort{47831};
    int     pollIntervalMs{750};
    int     stabilityWindowMs{2500};
    bool    showInTray{true};
};

/// Path of Exile integration settings — see the "poe" config object.
/// The design explicitly rejects any auto-detected "most frequent name"
/// heuristic for identifying the local player: with no configured character,
/// character/class/level/deaths are simply omitted from presence rather than
/// guessed.
struct PoeConfig {
    QStringList characters;   ///< Character name(s) whose log lines update presence.
    QString     logPathOverride;   ///< Optional explicit Client.txt/LatestClient.txt path or dir.
};

class ConfigStore : public QObject {
    Q_OBJECT
public:
    explicit ConfigStore(QObject* parent = nullptr);

    /// Load from disk (creates defaults if the file doesn't exist).
    bool load();
    /// Save current state to disk.
    bool save() const;

    [[nodiscard]] const RuleSet&    ruleSet()   const noexcept { return m_ruleSet;   }
    [[nodiscard]] const AppSettings& settings() const noexcept { return m_settings; }
    [[nodiscard]] RuleSet&    ruleSet()    noexcept { return m_ruleSet;  }
    [[nodiscard]] AppSettings& settings()  noexcept { return m_settings; }

    /// Idle-tier (AFK / Away-from-computer) config — parsed from the "idle"
    /// object in config JSON, defaulting any missing field (see ConfigStore.cpp).
    [[nodiscard]] const IdleConfig& idleConfig() const noexcept { return m_idleConfig; }
    [[nodiscard]] IdleConfig&       idleConfig()       noexcept { return m_idleConfig; }

    /// Custom-override (the "Custom" tab) config — parsed from the "custom"
    /// object in config JSON, defaulting any missing field (see ConfigStore.cpp).
    [[nodiscard]] const CustomOverrideConfig& customConfig() const noexcept { return m_customConfig; }
    [[nodiscard]] CustomOverrideConfig&       customConfig()       noexcept { return m_customConfig; }

    /// Path of Exile config — parsed from the "poe" object in config JSON.
    [[nodiscard]] const PoeConfig& poeConfig() const noexcept { return m_poeConfig; }
    [[nodiscard]] PoeConfig&       poeConfig()       noexcept { return m_poeConfig; }

    /// Art-asset metadata: image key -> hover text. The local PNG path is
    /// derived from ArtStore::localPathForKey(key), not stored here.
    [[nodiscard]] const QMap<QString, QString>& assetKeys() const noexcept { return m_assetKeys; }
    void setAssetKey(const QString& key, const QString& hoverText) { m_assetKeys.insert(key, hoverText); }

    /// Absolute path of the active config file.
    [[nodiscard]] QString configFilePath() const;

    /// Test seam: override the resolved config path before load()/save().
    void setConfigPathForTest(const QString& path) { m_configPath = path; }
    void setSeedPathForTest(const QString& path)   { m_seedPath = path; }

signals:
    void configLoaded();
    void configSaved();
    void configError(const QString& message);

private:
    static QString resolveConfigPath();
    bool parseJson(const QByteArray& rawData);
    [[nodiscard]] QByteArray serialiseJson() const;
    /// Idempotent in-place upgrades of loaded rules (e.g. terminal title fallback).
    void migrateRuleTemplates();

    RuleSet     m_ruleSet;
    AppSettings m_settings;
    IdleConfig  m_idleConfig;
    CustomOverrideConfig   m_customConfig;
    PoeConfig               m_poeConfig;
    QMap<QString, QString> m_assetKeys;
    QString     m_configPath;
    QString     m_seedPath;   ///< <exe dir>/config/omnipresence.json, copied on first run
};

} // namespace OmniPresence
