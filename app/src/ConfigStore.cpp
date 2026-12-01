// ConfigStore.cpp — JSON config load/save with %APPDATA% resolution.
#include "ConfigStore.h"
#include <QFile>
#include <QSaveFile>
#include <QDir>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QJsonArray>
#include <QStandardPaths>
#include <QDebug>
#include <QUuid>
#include <QCoreApplication>
#include <algorithm>

namespace OmniPresence {

// ── AppSettings JSON helpers ──────────────────────────────────────────────────

// The on-disk schema is the documented/flat one (see config/omnipresence.example.json
// and docs/DISCORD_SETUP.md): settings live at the JSON root, the Discord app ID
// is "discordApplicationId", the port is "localContextPort", the stability window
// is "focusStableMs", and rules are a top-level "rules" array. Earlier scaffolding
// of this class invented a different nested schema; we read both for safety but
// write the documented one.

static QJsonObject settingsToJson(const AppSettings& s) {
    QJsonObject obj;
    obj[QStringLiteral("discordApplicationId")] = s.discordAppId;
    obj[QStringLiteral("privacyMode")]          = s.privacyMode;
    obj[QStringLiteral("startWithWindows")]     = s.startWithWindows;
    obj[QStringLiteral("localContextPort")]     = static_cast<int>(s.contextServerPort);
    obj[QStringLiteral("pollIntervalMs")]       = s.pollIntervalMs;
    obj[QStringLiteral("focusStableMs")]        = s.stabilityWindowMs;
    obj[QStringLiteral("showInTray")]           = s.showInTray;
    return obj;
}

// Read a string that may be stored as a JSON string or a (large) number.
static QString readId(const QJsonObject& obj, const QString& a, const QString& b) {
    QJsonValue v = obj.contains(a) ? obj.value(a) : obj.value(b);
    if (v.isString()) return v.toString();
    if (v.isDouble()) return QString::number(static_cast<qulonglong>(v.toDouble()));
    return {};
}

static AppSettings settingsFromJson(const QJsonObject& obj) {
    AppSettings s;
    s.discordAppId       = readId(obj, QStringLiteral("discordApplicationId"),
                                       QStringLiteral("discordAppId"));
    // Missing, empty or the example's "YOUR_DISCORD_APP_ID_HERE" placeholder:
    // use OmniPresence's own app so Connect works with no hand-editing.
    bool numeric = false;
    if (s.discordAppId.toULongLong(&numeric) == 0 || !numeric)
        s.discordAppId = kDefaultDiscordAppId;
    s.privacyMode        = obj[QStringLiteral("privacyMode")].toBool(false);
    s.startWithWindows   = obj[QStringLiteral("startWithWindows")].toBool(false);
    s.contextServerPort  = static_cast<quint16>(
        obj.contains(QStringLiteral("localContextPort"))
            ? obj[QStringLiteral("localContextPort")].toInt(47831)
            : obj[QStringLiteral("contextServerPort")].toInt(47831));
    s.pollIntervalMs     = obj[QStringLiteral("pollIntervalMs")].toInt(750);
    s.stabilityWindowMs  =
        obj.contains(QStringLiteral("focusStableMs"))
            ? obj[QStringLiteral("focusStableMs")].toInt(2500)
            : obj[QStringLiteral("stabilityWindowMs")].toInt(2500);
    s.showInTray         = obj[QStringLiteral("showInTray")].toBool(true);
    return s;
}

// ── IdleConfig JSON helpers (Phase 3) ───────────────────────────────────────────

// Shipped default — matches config/omnipresence.json / omnipresence.example.json
// and the assets/icons/away.png staged for the "Away from computer" card.
// OmniPresence uses full raw.githubusercontent URLs (not Discord portal asset
// keys) as largeImageKey, same as every other rule's icon.
static const QString kDefaultAwayImageKey = QStringLiteral(
    "https://raw.githubusercontent.com/jonathanavis96/OmniPresence/main/assets/icons/away.png");

static QJsonObject idleConfigToJson(const IdleConfig& cfg) {
    QJsonObject obj;
    obj[QStringLiteral("enabled")]      = cfg.enabled;
    obj[QStringLiteral("afkSeconds")]   = static_cast<double>(cfg.afkSeconds);
    obj[QStringLiteral("awaySeconds")]  = static_cast<double>(cfg.awaySeconds);
    obj[QStringLiteral("afkLabel")]     = cfg.afkLabel;
    obj[QStringLiteral("awayLabel")]    = cfg.awayLabel;
    obj[QStringLiteral("awayImageKey")] = cfg.awayImageKey;
    return obj;
}

// Any field missing from the JSON (including the whole "idle" object being
// absent — obj is then default-constructed/empty) falls back to the shipped
// defaults below, matching config/omnipresence.example.json's "idle" block.
// A threshold must be a positive number of seconds. Casting a negative double to
// quint64 is undefined (in practice it wraps to ~1.8e19, so idle never fires), and
// anything under 1 s truncates to 0, marking the user AFK permanently — fall back
// to the default instead.
static quint64 idleSeconds(const QJsonValue& v, quint64 fallback) {
    const double d = v.toDouble(static_cast<double>(fallback));
    return (d >= 1 && d < 1e12) ? static_cast<quint64>(d) : fallback;
}

static IdleConfig idleConfigFromJson(const QJsonObject& obj) {
    IdleConfig cfg;
    cfg.enabled      = obj[QStringLiteral("enabled")].toBool(true);
    cfg.afkSeconds   = idleSeconds(obj[QStringLiteral("afkSeconds")], 120);
    cfg.awaySeconds  = idleSeconds(obj[QStringLiteral("awaySeconds")], 600);
    cfg.afkLabel     = obj[QStringLiteral("afkLabel")].toString(QStringLiteral("AFK"));
    cfg.awayLabel    = obj[QStringLiteral("awayLabel")].toString(QStringLiteral("Away from computer"));
    cfg.awayImageKey = obj[QStringLiteral("awayImageKey")].toString(kDefaultAwayImageKey);
    return cfg;
}

// ── CustomOverrideConfig JSON helpers (Custom tab) ──────────────────────────────

static QString customModeToString(CustomMode m) {
    return m == CustomMode::Cycle ? QStringLiteral("cycle") : QStringLiteral("single");
}
static CustomMode customModeFromString(const QString& s) {
    return s == QLatin1String("cycle") ? CustomMode::Cycle : CustomMode::Single;
}

static QJsonObject customPresetToJson(const CustomPreset& p) {
    QJsonObject o;
    o[QStringLiteral("id")]             = p.id;
    o[QStringLiteral("label")]          = p.label;
    o[QStringLiteral("name")]           = p.name;
    o[QStringLiteral("details")]        = p.details;
    o[QStringLiteral("state")]          = p.state;
    o[QStringLiteral("activityType")]   = activityTypeToString(p.activityType);
    o[QStringLiteral("largeImageKey")]  = p.largeImageKey;
    o[QStringLiteral("largeImageText")] = p.largeImageText;
    o[QStringLiteral("smallImageKey")]  = p.smallImageKey;
    o[QStringLiteral("smallImageText")] = p.smallImageText;
    o[QStringLiteral("includeInCycle")] = p.includeInCycle;
    return o;
}
static CustomPreset customPresetFromJson(const QJsonObject& o) {
    CustomPreset p;
    p.id             = o[QStringLiteral("id")].toString();
    if (p.id.isEmpty())   // backfill presets saved before ids existed
        p.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    p.label          = o[QStringLiteral("label")].toString(QStringLiteral("Custom"));
    p.name           = o[QStringLiteral("name")].toString();
    p.details        = o[QStringLiteral("details")].toString();
    p.state          = o[QStringLiteral("state")].toString();
    p.activityType   = activityTypeFromString(o[QStringLiteral("activityType")].toString());
    p.largeImageKey  = o[QStringLiteral("largeImageKey")].toString();
    p.largeImageText = o[QStringLiteral("largeImageText")].toString();
    p.smallImageKey  = o[QStringLiteral("smallImageKey")].toString();
    p.smallImageText = o[QStringLiteral("smallImageText")].toString();
    p.includeInCycle = o[QStringLiteral("includeInCycle")].toBool(true);
    return p;
}

static QJsonObject customConfigToJson(const CustomOverrideConfig& cfg) {
    QJsonObject obj;
    obj[QStringLiteral("enabled")]         = cfg.enabled;
    obj[QStringLiteral("mode")]            = customModeToString(cfg.mode);
    obj[QStringLiteral("activeIndex")]     = cfg.activeIndex;
    obj[QStringLiteral("intervalSeconds")] = cfg.intervalSeconds;

    QJsonArray presets;
    for (const CustomPreset& p : cfg.presets) presets.append(customPresetToJson(p));
    obj[QStringLiteral("presets")] = presets;

    QJsonArray lib;
    for (const CustomImageAsset& a : cfg.imageLibrary) {
        QJsonObject ao;
        ao[QStringLiteral("label")] = a.label;
        ao[QStringLiteral("url")]   = a.url;
        lib.append(ao);
    }
    obj[QStringLiteral("imageLibrary")] = lib;
    return obj;
}

// A missing "custom" object (or any missing field) leaves the override off with
// empty lists — the shipped default, so an untouched install never overrides.
static CustomOverrideConfig customConfigFromJson(const QJsonObject& obj) {
    CustomOverrideConfig cfg;
    cfg.enabled         = obj[QStringLiteral("enabled")].toBool(false);
    cfg.mode            = customModeFromString(obj[QStringLiteral("mode")].toString());
    cfg.activeIndex     = obj[QStringLiteral("activeIndex")].toInt(0);
    cfg.intervalSeconds = std::max(0.5, obj[QStringLiteral("intervalSeconds")].toDouble(4.0));

    const QJsonArray presets = obj[QStringLiteral("presets")].toArray();
    for (const QJsonValue& v : presets) cfg.presets.append(customPresetFromJson(v.toObject()));

    const QJsonArray lib = obj[QStringLiteral("imageLibrary")].toArray();
    for (const QJsonValue& v : lib) {
        const QJsonObject ao = v.toObject();
        cfg.imageLibrary.append(CustomImageAsset{
            ao[QStringLiteral("label")].toString(),
            ao[QStringLiteral("url")].toString()});
    }
    return cfg;
}

// ── PoeConfig JSON helpers ──────────────────────────────────────────────────────

static QJsonObject poeConfigToJson(const PoeConfig& cfg) {
    QJsonObject obj;
    QJsonArray characters;
    for (const QString& c : cfg.characters) characters.append(c);
    obj[QStringLiteral("characters")] = characters;
    obj[QStringLiteral("logPath")]    = cfg.logPathOverride;
    return obj;
}

// A missing "poe" object (or missing "characters") leaves the list empty —
// the shipped default. With no configured character, PoeActivityInferencer
// omits character/class/level/deaths from presence entirely rather than
// guessing (see the design's rejection of a "most frequent name" heuristic).
static PoeConfig poeConfigFromJson(const QJsonObject& obj) {
    PoeConfig cfg;
    const QJsonArray characters = obj.value(QStringLiteral("characters")).toArray();
    for (const QJsonValue& v : characters) {
        const QString name = v.toString().trimmed();
        if (!name.isEmpty()) cfg.characters << name;
    }
    cfg.logPathOverride = obj.value(QStringLiteral("logPath")).toString();
    return cfg;
}

// ── ConfigStore ───────────────────────────────────────────────────────────────

ConfigStore::ConfigStore(QObject* parent)
    : QObject(parent)
    , m_configPath(resolveConfigPath())
    , m_seedPath(QCoreApplication::instance()
                     ? QDir(QCoreApplication::applicationDirPath())
                           .filePath(QStringLiteral("config/omnipresence.json"))
                     : QString())
{}

QString ConfigStore::resolveConfigPath() {
#ifdef _WIN32
    // %APPDATA%\OmniPresence\OmniPresence\config.json (organisation + application name)
    const QString appData = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    return QDir(appData).filePath(QStringLiteral("config.json"));
#else
    // Dev fallback: config/omnipresence.json relative to working directory.
    return QStringLiteral("config/omnipresence.json");
#endif
}

QString ConfigStore::configFilePath() const {
    return m_configPath;
}

bool ConfigStore::load() {
    QFile file(m_configPath);
    if (!file.exists()) {
        // First run on this PC: start from the default config shipped next to
        // the exe (rules, idle, assets, app ID) and write it out, so a new
        // machine works after one click instead of needing a hand-copied file.
        if (!m_seedPath.isEmpty() && QFile::exists(m_seedPath)) {
            QFile seed(m_seedPath);
            if (seed.open(QIODevice::ReadOnly) && parseJson(seed.readAll())) {
                qDebug() << "[ConfigStore] First run — seeded" << m_configPath
                         << "from" << m_seedPath;
                save();
                emit configLoaded();
                return true;
            }
            qWarning() << "[ConfigStore] Could not use seed config" << m_seedPath
                       << "— using built-in defaults.";
        }
        qDebug() << "[ConfigStore] Config not found at" << m_configPath << "— using defaults.";
        // No JSON to parse, but IdleConfig's own struct default has
        // enabled=false (so a bare-evaluate() caller that forgets to load
        // config never accidentally gets idle overrides) — that is NOT the
        // shipped default. Route through idleConfigFromJson(empty) so a
        // fresh install still gets enabled=true, 120 s / 600 s, etc.
        m_idleConfig = idleConfigFromJson(QJsonObject());
        m_customConfig = customConfigFromJson(QJsonObject());   // off by default
        m_poeConfig = poeConfigFromJson(QJsonObject());         // no characters by default
        emit configLoaded();
        return true;   // Fresh install — defaults are fine.
    }
    if (!file.open(QIODevice::ReadOnly)) {
        const QString msg = QStringLiteral("ConfigStore: cannot open %1: %2")
                                .arg(m_configPath, file.errorString());
        qWarning() << msg;
        emit configError(msg);
        return false;
    }
    const bool ok = parseJson(file.readAll());
    if (ok) emit configLoaded();
    return ok;
}

bool ConfigStore::save() const {
    // Ensure the directory exists.
    QDir dir = QFileInfo(m_configPath).absoluteDir();
    if (!dir.exists() && !dir.mkpath(dir.absolutePath())) {
        const QString msg = QStringLiteral("ConfigStore: cannot create directory %1")
                                .arg(dir.absolutePath());
        qWarning() << msg;
        const_cast<ConfigStore*>(this)->configError(msg);
        return false;
    }

    // QSaveFile writes a temp file and renames it over the target on commit(),
    // so a full disk or a crash mid-write leaves the previous config intact
    // instead of a truncated one that fails to parse on the next start.
    QSaveFile file(m_configPath);
    const QByteArray json = serialiseJson();
    if (!file.open(QIODevice::WriteOnly) || file.write(json) != json.size() || !file.commit()) {
        const QString msg = QStringLiteral("ConfigStore: cannot write %1: %2")
                                .arg(m_configPath, file.errorString());
        qWarning() << msg;
        const_cast<ConfigStore*>(this)->configError(msg);
        return false;
    }
    const_cast<ConfigStore*>(this)->configSaved();
    return true;
}

// Artwork used to be served from the omnipresence-work branch. A config written
// before that changed holds those URLs verbatim in every rule's image keys, in
// idle.awayImageKey and in each custom preset — and parseJson takes persisted
// values over the new defaults, so an upgraded install would keep resolving
// against a branch that is no longer maintained (and loses every icon outright
// if it is ever deleted).
//
// Rewriting the raw JSON before parsing migrates all of them at once, whatever
// field they sit in, rather than needing a per-field walk that a later field
// would quietly escape. Idempotent: after the first load there is nothing left
// to match.
// The match is the complete upstream prefix, host and owner included, not just
// the path tail: a fork's own .../<someone-else>/OmniPresence/omnipresence-work/
// URL would otherwise be rewritten to that fork's main branch, and the next save
// would persist the corruption.
static QByteArray migrateAssetBranchUrls(const QByteArray& data) {
    static const QByteArray kOld =
        "https://raw.githubusercontent.com/jonathanavis96/OmniPresence"
        "/omnipresence-work/assets/icons/";
    static const QByteArray kNew =
        "https://raw.githubusercontent.com/jonathanavis96/OmniPresence"
        "/main/assets/icons/";
    if (!data.contains(kOld)) return data;
    QByteArray out = data;
    out.replace(kOld, kNew);
    return out;
}

bool ConfigStore::parseJson(const QByteArray& rawData) {
    const QByteArray data = migrateAssetBranchUrls(rawData);
    QJsonParseError err;
    const QJsonDocument doc = QJsonDocument::fromJson(data, &err);
    // A root that parses but is not an object ("[]", "null", a bare string) holds
    // no settings either; accepting it would load every default and the next
    // save would silently replace the file.
    const QString problem = err.error != QJsonParseError::NoError ? err.errorString()
                          : !doc.isObject() ? QStringLiteral("root is not a JSON object")
                          : QString();
    if (!problem.isEmpty()) {
        // Any later save() (every settings toggle saves) overwrites this file
        // with in-memory state, which is defaults on a first load. Keep the
        // user's bytes beside it so a hand-edit typo cannot cost them their rules.
        // An existing backup is never replaced: it holds the oldest (likeliest
        // complete) copy, and a later failure may be an emptied or truncated file.
        const QString backup = m_configPath + QStringLiteral(".corrupt");
        QSaveFile bak(backup);
        const bool kept = QFile::exists(backup)
                          || (bak.open(QIODevice::WriteOnly) && bak.write(rawData) == rawData.size()
                              && bak.commit());
        const QString msg = QStringLiteral("ConfigStore: JSON parse error — %1%2")
                                .arg(problem, kept ? QStringLiteral(" (a copy is kept at %1)").arg(backup)
                                                   : QString());
        qWarning() << msg;
        emit configError(msg);
        return false;
    }
    const QJsonObject root = doc.object();
    // Documented schema keeps settings at the root; the older form nested them
    // under "settings". Pick whichever is present.
    const QJsonObject settingsObj =
        root.contains(QStringLiteral("settings"))
            ? root[QStringLiteral("settings")].toObject()
            : root;
    m_settings = settingsFromJson(settingsObj);
    // Rules: documented schema is a top-level "rules" array (which RuleSet reads
    // off whatever object it's given); older form nested it under "ruleSet".
    m_ruleSet  = root.contains(QStringLiteral("ruleSet"))
            ? RuleSet::fromJson(root[QStringLiteral("ruleSet")].toObject())
            : RuleSet::fromJson(root);
    migrateRuleTemplates();
    // Idle-tier (AFK / Away-from-computer) config. Optional top-level object —
    // any/all missing fields default (see idleConfigFromJson).
    m_idleConfig = idleConfigFromJson(root.value(QStringLiteral("idle")).toObject());

    // Custom-override (the "Custom" tab). Optional top-level object — absent =
    // override off (see customConfigFromJson).
    m_customConfig = customConfigFromJson(root.value(QStringLiteral("custom")).toObject());
    // Path of Exile integration. Optional top-level object — absent = no
    // configured character (see poeConfigFromJson).
    m_poeConfig = poeConfigFromJson(root.value(QStringLiteral("poe")).toObject());
    // Art-asset metadata (key -> hover text). Optional top-level object.
    m_assetKeys.clear();
    const QJsonObject assets = root.value(QStringLiteral("assetKeys")).toObject();
    for (auto it = assets.constBegin(); it != assets.constEnd(); ++it)
        m_assetKeys.insert(it.key(), it.value().toString());
    return true;
}

void ConfigStore::migrateRuleTemplates() {
    // Ensure terminal rules fall back to the live window title when no
    // integration context is present (fixes "Working on " rendering blank
    // for a terminal whose title is e.g. "RAM"). Idempotent: only touches a
    // templated field that doesn't already reference window.title.
    bool changed = false;
    const QList<Rule> rules = m_ruleSet.rules();   // copy to iterate
    for (Rule r : rules) {
        if (r.matchIntegrationSource != QLatin1String("terminal"))
            continue;
        bool touched = false;
        // Add the window.title fallback to the DETAILS line only (so a terminal
        // titled "RAM" shows "Working on RAM"). Deliberately NOT the state line —
        // that would duplicate the title as a redundant third line.
        if (!r.detailsTemplate.contains(QLatin1String("window.title")) &&
            r.detailsTemplate.contains(QLatin1String("{{"))) {
            r.detailsTemplate.replace(QLatin1String("}}"), QLatin1String(" or window.title}}"));
            touched = true;
        }
        // Undo any earlier over-eager migration that added it to the state line.
        if (r.stateTemplate.contains(QLatin1String(" or window.title}}"))) {
            r.stateTemplate.replace(QLatin1String(" or window.title}}"), QLatin1String("}}"));
            touched = true;
        }
        if (touched) { m_ruleSet.updateRule(r); changed = true; }
    }
    if (changed) qDebug() << "[ConfigStore] migrated terminal rule templates (window.title fallback)";
}

QByteArray ConfigStore::serialiseJson() const {
    // Write the documented flat schema: settings at the root + a top-level
    // "rules" array, so a saved file matches config/omnipresence.example.json
    // and reloads cleanly.
    QJsonObject root = settingsToJson(m_settings);
    root[QStringLiteral("rules")] = m_ruleSet.toJson().value(QStringLiteral("rules"));
    root[QStringLiteral("idle")] = idleConfigToJson(m_idleConfig);
    root[QStringLiteral("custom")] = customConfigToJson(m_customConfig);
    root[QStringLiteral("poe")]    = poeConfigToJson(m_poeConfig);
    QJsonObject assets;
    for (auto it = m_assetKeys.constBegin(); it != m_assetKeys.constEnd(); ++it)
        assets[it.key()] = it.value();
    root[QStringLiteral("assetKeys")] = assets;
    return QJsonDocument(root).toJson(QJsonDocument::Indented);
}

} // namespace OmniPresence
