// test_config_assets.cpp — assetKeys persistence round-trip.
#include <QtTest>
#include <QTemporaryDir>
#include <QFile>
#include "ConfigStore.h"
#include "RuleEngine.h"       // IdleConfig
#include "CustomOverride.h"   // CustomOverrideConfig

using namespace OmniPresence;

class TestConfigAssets : public QObject {
    Q_OBJECT
private slots:
    void assetKeysRoundTrip() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString path = tmp.filePath(QStringLiteral("c.json"));

        ConfigStore a;
        a.setConfigPathForTest(path);
        a.setAssetKey(QStringLiteral("osrs"), QStringLiteral("Playing OSRS"));
        a.setAssetKey(QStringLiteral("code"), QStringLiteral("Writing code"));
        QVERIFY(a.save());

        ConfigStore b;
        b.setConfigPathForTest(path);
        QVERIFY(b.load());
        QCOMPARE(b.assetKeys().value(QStringLiteral("osrs")), QStringLiteral("Playing OSRS"));
        QCOMPARE(b.assetKeys().value(QStringLiteral("code")), QStringLiteral("Writing code"));
    }

    // A new PC: no config file, no seed — Connect must still have an app ID.
    void defaultAppIdOnFreshInstall() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        ConfigStore a;
        a.setConfigPathForTest(tmp.filePath(QStringLiteral("none.json")));
        a.setSeedPathForTest(QString());
        QVERIFY(a.load());
        QCOMPARE(a.settings().discordAppId, kDefaultDiscordAppId);
    }

    // The example file's placeholder (or an empty value) falls back to the default.
    void placeholderAppIdFallsBackToDefault() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString path = tmp.filePath(QStringLiteral("p.json"));
        for (const QByteArray& v : {QByteArray("\"YOUR_DISCORD_APP_ID_HERE\""), QByteArray("\"\"")}) {
            QFile f(path);
            QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
            f.write("{\"discordApplicationId\": " + v + ", \"rules\": []}");
            f.close();
            ConfigStore a;
            a.setConfigPathForTest(path);
            QVERIFY(a.load());
            QCOMPARE(a.settings().discordAppId, kDefaultDiscordAppId);
        }
    }

    // First run with a shipped seed: its contents load and are written out.
    void seedsConfigOnFirstRun() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString seed = tmp.filePath(QStringLiteral("seed.json"));
        const QString path = tmp.filePath(QStringLiteral("appdata/config.json"));
        QFile f(seed);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("{\"discordApplicationId\": \"123456789\", \"rules\": []}");
        f.close();
        ConfigStore a;
        a.setConfigPathForTest(path);
        a.setSeedPathForTest(seed);
        QVERIFY(a.load());
        QCOMPARE(a.settings().discordAppId, QStringLiteral("123456789"));
        QVERIFY(QFile::exists(path));
    }

    // The example is what a new PC loads on first run, with no opt-in. A Public
    // rule that needs no integration must never show a document, note or folder title:
    // window.doctitle is the open file's name. (Spotify's window.title is the
    // track, which is that rule's purpose.)
    void shippedDefaultsAreTitleSafe() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        ConfigStore a;
        a.setConfigPathForTest(tmp.filePath(QStringLiteral("appdata/config.json")));
        a.setSeedPathForTest(QStringLiteral(OMNI_SOURCE_DIR "/config/omnipresence.example.json"));
        QVERIFY(a.load());
        QVERIFY(a.ruleSet().rules().size() > 10);
        for (const Rule& r : a.ruleSet().rules()) {
            if (r.privacyLevel != PrivacyLevel::Public) continue;
            // A rule gated on an integration (the terminal hook, RuneLite, the
            // browser extension) only fires after the user installed that
            // integration, so it is opted in already.
            if (!r.matchIntegrationSource.isEmpty()) continue;
            for (const QString& t : {r.activityNameTemplate, r.detailsTemplate, r.stateTemplate}) {
                QVERIFY2(!t.contains(QLatin1String("window.doctitle")), qPrintable(r.name + ": " + t));
                if (r.name != QLatin1String("Spotify"))
                    QVERIFY2(!t.contains(QLatin1String("window.title")), qPrintable(r.name + ": " + t));
            }
        }
    }

    // Phase 3 (Task 3.3): a fresh install (no config file yet) must still get
    // the shipped idle defaults — enabled=true, 120 s / 600 s thresholds, the
    // default labels, and the full raw.githubusercontent away icon URL.
    void idleDefaultsOnFreshInstall() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString path = tmp.filePath(QStringLiteral("fresh.json"));   // does not exist

        ConfigStore a;
        a.setConfigPathForTest(path);
        QVERIFY(a.load());

        const IdleConfig& idle = a.idleConfig();
        QCOMPARE(idle.enabled,      true);
        QCOMPARE(idle.afkSeconds,   quint64(120));
        QCOMPARE(idle.awaySeconds,  quint64(600));
        QCOMPARE(idle.afkLabel,     QStringLiteral("AFK"));
        QCOMPARE(idle.awayLabel,    QStringLiteral("Away from computer"));
        QCOMPARE(idle.awayImageKey, QStringLiteral(
            "https://raw.githubusercontent.com/jonathanavis96/OmniPresence/main/assets/icons/away.png"));
    }

    // A config file that omits the "idle" object entirely (or omits individual
    // fields within it) must also default rather than error/zero-out.
    void idlePartialConfigDefaultsMissingFields() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString path = tmp.filePath(QStringLiteral("partial.json"));

        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(QByteArrayLiteral(R"({
            "idle": { "awaySeconds": 300 }
        })"));
        f.close();

        ConfigStore a;
        a.setConfigPathForTest(path);
        QVERIFY(a.load());

        const IdleConfig& idle = a.idleConfig();
        QCOMPARE(idle.enabled,     true);          // defaulted — not present
        QCOMPARE(idle.afkSeconds,  quint64(120));   // defaulted — not present
        QCOMPARE(idle.awaySeconds, quint64(300));   // explicit value honoured
        QCOMPARE(idle.afkLabel,    QStringLiteral("AFK"));
        QCOMPARE(idle.awayLabel,   QStringLiteral("Away from computer"));
    }

    // A config written while artwork lived on the omnipresence-work branch must
    // be migrated to main on load — persisted values beat the new defaults, so
    // without this an upgraded install keeps pointing at a branch that is no
    // longer maintained. Covers both a rule image key and idle.awayImageKey,
    // since the two are read by completely different code paths.
    void assetUrlsMigrateFromWorkBranchToMain() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString path = tmp.filePath(QStringLiteral("legacy-urls.json"));

        const QByteArray oldBase =
            "https://raw.githubusercontent.com/jonathanavis96/OmniPresence"
            "/omnipresence-work/assets/icons/";
        QByteArray legacy;
        legacy += "{\n  \"idle\": { \"awayImageKey\": \"";
        legacy += oldBase + "away.png";
        legacy += "\" },\n  \"rules\": [ {\n";
        legacy += "    \"enabled\": true, \"priority\": 1, \"name\": \"OBS\",\n";
        legacy += "    \"matchProcessName\": \"obs64.exe\",\n";
        legacy += "    \"largeImageKey\": \"";
        legacy += oldBase + "obs.png";
        legacy += "\",\n";
        // A fork's own artwork must survive untouched — migration is scoped to
        // this project's URLs, not to any repository named OmniPresence.
        legacy += "    \"smallImageKey\": \"https://raw.githubusercontent.com/acme"
                  "/OmniPresence/omnipresence-work/assets/icons/fork.png\"\n";
        legacy += "  } ]\n}\n";

        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(legacy);
        f.close();

        ConfigStore a;
        a.setConfigPathForTest(path);
        QVERIFY(a.load());

        const QString expectedAway = QStringLiteral(
            "https://raw.githubusercontent.com/jonathanavis96/OmniPresence/main/assets/icons/away.png");
        QCOMPARE(a.idleConfig().awayImageKey, expectedAway);

        const QList<Rule> rules = a.ruleSet().rules();
        QCOMPARE(rules.size(), 1);
        QCOMPARE(rules.at(0).largeImageKey, QStringLiteral(
            "https://raw.githubusercontent.com/jonathanavis96/OmniPresence/main/assets/icons/obs.png"));
        QCOMPARE(rules.at(0).smallImageKey, QStringLiteral(
            "https://raw.githubusercontent.com/acme/OmniPresence/omnipresence-work/assets/icons/fork.png"));

        // Idempotent: saving the migrated config and loading it again must be a
        // no-op, not a second rewrite.
        QVERIFY(a.save());
        ConfigStore b;
        b.setConfigPathForTest(path);
        QVERIFY(b.load());
        QCOMPARE(b.idleConfig().awayImageKey, expectedAway);
    }

    // GUI-persisted idle config round-trips through save()/load().
    void idleConfigRoundTrip() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString path = tmp.filePath(QStringLiteral("idle-rt.json"));

        ConfigStore a;
        a.setConfigPathForTest(path);
        IdleConfig& cfg = a.idleConfig();
        cfg.enabled     = false;
        cfg.afkSeconds  = 90;
        cfg.awaySeconds = 300;
        QVERIFY(a.save());

        ConfigStore b;
        b.setConfigPathForTest(path);
        QVERIFY(b.load());
        QCOMPARE(b.idleConfig().enabled,     false);
        QCOMPARE(b.idleConfig().afkSeconds,  quint64(90));
        QCOMPARE(b.idleConfig().awaySeconds, quint64(300));
    }

    // ── Custom override (the "Custom" tab) ──────────────────────────────────

    // A fresh install must leave the override OFF with no presets — an untouched
    // config never overrides normal rules.
    void customDefaultsOffOnFreshInstall() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        ConfigStore a;
        a.setConfigPathForTest(tmp.filePath(QStringLiteral("fresh-custom.json")));
        QVERIFY(a.load());

        QCOMPARE(a.customConfig().enabled, false);
        QVERIFY(a.customConfig().presets.isEmpty());
        QCOMPARE(a.customConfig().mode, CustomMode::Single);
    }

    // Presets, mode, interval and imageLibrary round-trip through save()/load().
    void customConfigRoundTrip() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString path = tmp.filePath(QStringLiteral("custom-rt.json"));

        ConfigStore a;
        a.setConfigPathForTest(path);
        CustomOverrideConfig& cfg = a.customConfig();
        cfg.enabled         = true;
        cfg.mode            = CustomMode::Cycle;
        cfg.intervalSeconds = 7.5;
        CustomPreset p1; p1.label = QStringLiteral("Hi"); p1.name = QStringLiteral("hello");
        p1.largeImageKey = QStringLiteral("https://files.catbox.moe/a.png"); p1.includeInCycle = true;
        CustomPreset p2; p2.label = QStringLiteral("Bye"); p2.name = QStringLiteral("goodbye");
        p2.includeInCycle = false;
        cfg.presets << p1 << p2;
        cfg.imageLibrary << CustomImageAsset{QStringLiteral("a.png"), QStringLiteral("https://files.catbox.moe/a.png")};
        QVERIFY(a.save());

        ConfigStore b;
        b.setConfigPathForTest(path);
        QVERIFY(b.load());
        const CustomOverrideConfig& r = b.customConfig();
        QCOMPARE(r.enabled,         true);
        QCOMPARE(r.mode,            CustomMode::Cycle);
        QCOMPARE(r.intervalSeconds, 7.5);
        QCOMPARE(r.presets.size(),  2);
        QCOMPARE(r.presets.at(0).name,           QStringLiteral("hello"));
        QCOMPARE(r.presets.at(0).largeImageKey,  QStringLiteral("https://files.catbox.moe/a.png"));
        QCOMPARE(r.presets.at(0).includeInCycle, true);
        QCOMPARE(r.presets.at(1).includeInCycle, false);
        // Presets saved without an id (pre-id configs) are backfilled a stable id
        // on load so async work / activeIndex can track them across reorders.
        QVERIFY(!r.presets.at(0).id.isEmpty());
        QVERIFY(!r.presets.at(1).id.isEmpty());
        QVERIFY(r.presets.at(0).id != r.presets.at(1).id);
        QCOMPARE(r.imageLibrary.size(),          1);
        QCOMPARE(r.imageLibrary.at(0).url,       QStringLiteral("https://files.catbox.moe/a.png"));
    }

    // intervalSeconds is clamped to a minimum of 0.5 on load (a 0/negative value
    // in config must not produce a zero-interval timer). Sub-second cycling is
    // supported, so the floor is half a second rather than a whole one.
    void customIntervalClampedToMinimumHalfSecond() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString path = tmp.filePath(QStringLiteral("custom-interval.json"));
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(QByteArrayLiteral(R"({ "custom": { "intervalSeconds": 0 } })"));
        f.close();

        ConfigStore a;
        a.setConfigPathForTest(path);
        QVERIFY(a.load());
        QCOMPARE(a.customConfig().intervalSeconds, 0.5);
    }

    // resolve() maps a preset to a payload, but returns nullopt for a blank name
    // (Discord would render an empty name as the bare app name).
    void customResolveGuardsBlankName() {
        CustomOverrideConfig cfg;
        CustomPreset named;  named.name = QStringLiteral("hello");  named.details = QStringLiteral("d");
        CustomPreset blank;  blank.name = QStringLiteral("   ");    // whitespace only
        cfg.presets << named << blank;

        const auto ok = cfg.resolve(0);
        QVERIFY(ok.has_value());
        QCOMPARE(ok->name,    QStringLiteral("hello"));
        QCOMPARE(ok->details, QStringLiteral("d"));

        QVERIFY(!cfg.resolve(1).has_value());   // blank name → nullopt
        QVERIFY(!cfg.resolve(5).has_value());   // out of range → nullopt
    }

    // cycleIndices() returns only the includeInCycle presets, in list order.
    void customCycleIndicesSkipsExcluded() {
        CustomOverrideConfig cfg;
        CustomPreset a; a.name = QStringLiteral("a"); a.includeInCycle = true;
        CustomPreset b; b.name = QStringLiteral("b"); b.includeInCycle = false;
        CustomPreset c; c.name = QStringLiteral("c"); c.includeInCycle = true;
        cfg.presets << a << b << c;

        const QList<int> idx = cfg.cycleIndices();
        QCOMPARE(idx.size(), 2);
        QCOMPARE(idx.at(0), 0);
        QCOMPARE(idx.at(1), 2);
    }

    // A blank-name preset must be dropped from the cycle even when includeInCycle
    // is set — otherwise its frame resolves to nothing and the override blinks
    // back to normal rules (new presets start unnamed + included).
    void customCycleIndicesSkipsBlankName() {
        CustomOverrideConfig cfg;
        CustomPreset a;     a.name = QStringLiteral("a"); a.includeInCycle = true;
        CustomPreset blank; blank.name = QStringLiteral("  "); blank.includeInCycle = true;
        CustomPreset c;     c.name = QStringLiteral("c"); c.includeInCycle = true;
        cfg.presets << a << blank << c;

        const QList<int> idx = cfg.cycleIndices();
        QCOMPARE(idx.size(), 2);
        QCOMPARE(idx.at(0), 0);
        QCOMPARE(idx.at(1), 2);   // the blank preset at 1 is skipped
    }

    // An unparseable config is copied to <path>.corrupt on load, because the next
    // save() (any settings toggle) replaces the file with in-memory defaults.
    void unparseableConfigIsKeptAsCorruptBackup() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString path = tmp.filePath(QStringLiteral("broken.json"));
        const QByteArray bytes = QByteArrayLiteral(R"({ "rules": [ { "name": "mine", } ] )");
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(bytes);
        f.close();

        ConfigStore a;
        a.setConfigPathForTest(path);
        QVERIFY(!a.load());
        QFile bak(path + QStringLiteral(".corrupt"));
        QVERIFY(bak.open(QIODevice::ReadOnly));
        QCOMPARE(bak.readAll(), bytes);
        bak.close();

        // A second failed load (here, an emptied file) must not replace the
        // earlier backup, which holds the user's rules.
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
        f.close();
        QVERIFY(!a.load());
        QVERIFY(bak.open(QIODevice::ReadOnly));
        QCOMPARE(bak.readAll(), bytes);
    }

    // Valid JSON whose root is not an object carries no settings; it must fail
    // the load rather than pass as an all-defaults config.
    void nonObjectRootFailsLoad() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString path = tmp.filePath(QStringLiteral("array-root.json"));
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(QByteArrayLiteral("[1, 2]"));
        f.close();

        ConfigStore a;
        a.setConfigPathForTest(path);
        QVERIFY(!a.load());
        QVERIFY(QFile::exists(path + QStringLiteral(".corrupt")));
    }

    // Negative or sub-second idle thresholds fall back to the defaults rather
    // than wrapping to ~1.8e19 s (idle never fires) or truncating to 0 s (always AFK).
    void idleThresholdsRejectBelowOneSecond() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString path = tmp.filePath(QStringLiteral("idle-negative.json"));
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(QByteArrayLiteral(R"({ "idle": { "afkSeconds": -5, "awaySeconds": 0.5 } })"));
        f.close();

        ConfigStore a;
        a.setConfigPathForTest(path);
        QVERIFY(a.load());
        QCOMPARE(a.idleConfig().afkSeconds,  quint64(120));
        QCOMPARE(a.idleConfig().awaySeconds, quint64(600));
    }

    // save() replaces the file atomically and a reload sees exactly what was saved.
    void saveOverwritesExistingConfig() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString path = tmp.filePath(QStringLiteral("overwrite.json"));
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(QByteArray(4096, ' ') + QByteArrayLiteral("{}"));
        f.close();

        ConfigStore a;
        a.setConfigPathForTest(path);
        QVERIFY(a.load());
        a.setAssetKey(QStringLiteral("k"), QStringLiteral("v"));
        QVERIFY(a.save());

        ConfigStore b;
        b.setConfigPathForTest(path);
        QVERIFY(b.load());
        QCOMPARE(b.assetKeys().value(QStringLiteral("k")), QStringLiteral("v"));
    }
};

QTEST_MAIN(TestConfigAssets)
#include "test_config_assets.moc"
