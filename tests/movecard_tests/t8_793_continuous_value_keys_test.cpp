/** @file t8_793_continuous_value_keys_test.cpp
 *  @brief t8-793: `SetName$` (the layer 3 name static) and `KeywordDefined$` (protection from each mana value
 *         among the defined permanents) on Mode$ Continuous lines. Server tests use made-up scripts.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_eval_cache.h"
#include "game/server_game.h"
#include "game/server_keyword_statics.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
#include "game/server_sba.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QProcessEnvironment>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr;

namespace
{

/// The reasons the real Forge script @p path (relative to cardsfolder) is still refused for.
QStringList realReasons(const QString &path)
{
    QFile file(QProcessEnvironment::systemEnvironment().value(QStringLiteral("FORGE_CARDSFOLDER")) + QLatin1Char('/') +
               path);
    if (!file.open(QIODevice::ReadOnly)) {
        return {QStringLiteral("test:unreadable ") + path};
    }
    const rules::CardScript script = rules::CardScript::parse(QString::fromUtf8(file.readAll()));
    QStringList reasons;
    for (const rules::CardFace &face : script.faces) {
        const rules::FaceSupport support = rules::checkSupport(face);
        reasons.append(support.vetoReasons);
        for (const auto &ability : support.abilities) {
            reasons.append(ability.reasons);
        }
    }
    reasons.removeDuplicates();
    return reasons;
}

QStringList faceReasons(const char *text)
{
    const rules::CardScript script = rules::CardScript::parse(QString::fromLatin1(text));
    const rules::FaceSupport support = rules::checkSupport(script.faces.at(0));
    QStringList reasons = support.vetoReasons;
    for (const auto &ability : support.abilities) {
        reasons.append(ability.reasons);
    }
    return reasons;
}

#define SKIP_WITHOUT_FORGE()                                                                                           \
    if (!QProcessEnvironment::systemEnvironment().contains(QStringLiteral("FORGE_CARDSFOLDER"))) {                     \
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";                                                                   \
    }

TEST(ContinuousValueKeys, RealSetNameAurasHaveNoReasons)
{
    SKIP_WITHOUT_FORGE();
    for (const char *path : {"w/witness_protection.txt", "h/honest_work.txt", "e/ensoul_ring.txt"}) {
        EXPECT_EQ(realReasons(QString::fromLatin1(path)), QStringList()) << path;
    }
}

TEST(ContinuousValueKeys, RealRebbecHasNoReasons)
{
    SKIP_WITHOUT_FORGE();
    EXPECT_EQ(realReasons(QStringLiteral("r/rebbec_architect_of_ascension.txt")), QStringList());
}

TEST(ContinuousValueKeys, UnreadFormsStayRefused)
{
    // A name the server can't compute, a gated rename and a keyword definition it doesn't expand.
    const QString setName = QStringLiteral("SetName");
    EXPECT_TRUE(faceReasons("Name:A\nTypes:Enchantment Aura\nK:Enchant:Creature\n"
                            "S:Mode$ Continuous | AffectedDefined$ Enchanted | SetName$ ChosenName\n")
                    .filter(setName)
                    .isEmpty() == false);
    EXPECT_TRUE(faceReasons("Name:B\nTypes:Creature Bird\nPT:1/1\n"
                            "S:Mode$ Continuous | AffectedDefined$ Self | SetName$ Swan | CheckSVar$ X | "
                            "SVarCompare$ GE3\nSVar:X:Count$Valid Creature.YouCtrl\n")
                    .filter(setName)
                    .isEmpty() == false);
    EXPECT_TRUE(faceReasons("Name:C\nTypes:Creature Bird\nPT:1/1\n"
                            "S:Mode$ Continuous | Affected$ Creature | SetName$ Swan\n")
                    .filter(setName)
                    .isEmpty() == false);
    EXPECT_FALSE(faceReasons("Name:D\nTypes:Enchantment\n"
                             "S:Mode$ Continuous | Affected$ Artifact.YouCtrl | AddKeyword$ Flying | "
                             "KeywordDefined$ Artifact.YouCtrl\n")
                     .isEmpty());
}

class QuietRng : public RNG_Abstract
{
public:
    unsigned int rand(int min, int) override
    {
        return static_cast<unsigned int>(min);
    }
};

class QuietUserInterface : public Server_AbstractUserInterface
{
public:
    QuietUserInterface(Server *_server, const ServerInfo_User &_userInfo) : Server_AbstractUserInterface(_server)
    {
        setUserInfo(_userInfo);
    }
    int getLastCommandTime() const override
    {
        return 0;
    }
    bool addSaidMessageSize(int) override
    {
        return true;
    }
    void sendProtocolItem(const Response &) override
    {
    }
    void sendProtocolItem(const SessionEvent &) override
    {
    }
    void sendProtocolItem(const GameEventContainer &) override
    {
    }
    void sendProtocolItem(const RoomEvent &) override
    {
    }
};

class ScriptedServer : public FakeServer
{
public:
    rules::CardScriptLibrary library;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"alpha", "Name:Test Alpha\nManaCost:2 G\nTypes:Legendary Creature Elf\nPT:2/2\n"},
    {"beta", "Name:Test Beta\nManaCost:2 G\nTypes:Legendary Creature Elf\nPT:2/2\n"},
    {"rename_aura", "Name:Test Rename Aura\nManaCost:1 U\nTypes:Enchantment Aura\nK:Enchant:Creature\n"
                    "S:Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Creature | SetName$ Test Alpha\n"},
    {"self_named", "Name:Test Self Named\nManaCost:1 W\nTypes:Creature Bird\nPT:1/1\n"
                   "S:Mode$ Continuous | AffectedDefined$ Self | SetName$ Test Swan\n"},
    {"mv_lord", "Name:Test Mv Lord\nManaCost:3 W\nTypes:Creature Human\nPT:3/4\n"
                "S:Mode$ Continuous | Affected$ Artifact.YouCtrl | AddKeyword$ Protection from EachCMCAmongDefined | "
                "KeywordDefined$ Artifact.YouCtrl\n"},
    {"rock_two", "Name:Test Rock Two\nManaCost:2\nTypes:Artifact\n"},
    {"rock_three", "Name:Test Rock Three\nManaCost:3\nTypes:Artifact\n"},
    {"rock_five", "Name:Test Rock Five\nManaCost:5\nTypes:Artifact\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const auto &[path, text] : kScripts) {
        const rules::CardScript parsed = rules::CardScript::parse(QString::fromLatin1(text));
        if (!parsed.faces.isEmpty() && !parsed.faces[0].name.isEmpty()) {
            deck.addCard(parsed.faces[0].name, "main");
            deck.addCard(parsed.faces[0].name, "main");
        }
    }
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ContinuousValueKeysServerTest : public ::testing::Test
{
protected:
    QuietRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        for (int i = 0; i < 3; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new QuietUserInterface(&server, users[i]);
        }
    }

    void TearDown() override
    {
        delete game;
        for (auto *ui : uis) {
            delete ui;
        }
        rng = nullptr;
    }

    void startGame(bool commander = false, bool automate = true)
    {
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = 3,
                          .gameTypes = QList<int>(),
                          .onlyBuddies = false,
                          .onlyRegistered = false,
                          .spectatorsAllowed = false,
                          .spectatorsNeedPassword = false,
                          .spectatorsCanTalk = false,
                          .spectatorsSeeEverything = false,
                          .startingLifeTotal = 40,
                          .shareDecklistsOnLoad = false,
                          .shufflePlayers = false,
                          .commanderRules = commander,
                          .automateCardEffects = automate};
        game = new Server_Game(config, &room);
        ResponseContainer rc(0);
        for (auto *ui : uis) {
            game->addPlayer(ui, rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < 3; ++i) {
            players[i] = qobject_cast<Server_Player *>(all.value(i));
            ASSERT_NE(players[i], nullptr);
            Command_DeckSelect cmd;
            cmd.set_deck(makeDeck());
            GameEventStorage ges;
            ASSERT_EQ(players[i]->cmdDeckSelect(cmd, rc, ges), Response::RespOk);
            players[i]->setReadyStart(true);
        }
        QMetaObject::invokeMethod(game, "doStartGameIfReady", Qt::DirectConnection, Q_ARG(bool, false));
        ASSERT_TRUE(game->getGameStarted());
        keepAllOpeningHands(game);
        game->setActivePhase(3);
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, to)->getCards();
                    CardToMove move;
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, to)->getCards()) {
                        if (!before.contains(moved)) {
                            return moved;
                        }
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static void attachCard(Server_Player *owner, Server_Card *attacher, Server_Player *hostPlayer, Server_Card *host)
    {
        Command_AttachCard cmd;
        cmd.set_start_zone(ZoneNames::TABLE);
        cmd.set_card_id(attacher->getId());
        if (host) {
            cmd.set_target_player_id(hostPlayer->getPlayerId());
            cmd.set_target_zone(ZoneNames::TABLE);
            cmd.set_target_card_id(host->getId());
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(owner->cmdAttachCard(cmd, rc, ges), Response::RespOk);
    }

    QString nameOf(const Server_Card *card)
    {
        return serverrules::factsOf(server.library, card, true).name;
    }

    int legendFindings()
    {
        int count = 0;
        for (const SbaFinding &finding : computeAdvisorySbas(game, server.library)) {
            count += finding.kind == SbaFinding::LegendRule ? 1 : 0;
        }
        return count;
    }

    QStringList protectionsOf(const Server_Card *card)
    {
        QStringList out;
        for (const QString &keyword : grantedKeywordsOf(game, server.library, card).keywords) {
            if (keyword.startsWith(QLatin1String("Protection"))) {
                out.append(keyword);
            }
        }
        out.sort();
        return out;
    }
};

TEST_F(ContinuousValueKeysServerTest, AuraRenamesWhileAttached)
{
    startGame();
    Server_Card *bear = put(players[1], QStringLiteral("Test Bear"));
    Server_Card *aura = put(players[0], QStringLiteral("Test Rename Aura"));
    EXPECT_EQ(nameOf(bear), QStringLiteral("Test Bear"));
    attachCard(players[0], aura, players[1], bear);
    EXPECT_EQ(nameOf(bear), QStringLiteral("Test Alpha"));
    attachCard(players[0], aura, nullptr, nullptr);
    EXPECT_EQ(nameOf(bear), QStringLiteral("Test Bear"));
}

TEST_F(ContinuousValueKeysServerTest, LegendRuleReadsTheSetName)
{
    startGame();
    put(players[0], QStringLiteral("Test Alpha"));
    Server_Card *beta = put(players[0], QStringLiteral("Test Beta"));
    Server_Card *aura = put(players[0], QStringLiteral("Test Rename Aura"));
    EXPECT_EQ(legendFindings(), 0);
    attachCard(players[0], aura, players[0], beta);
    EXPECT_EQ(legendFindings(), 1);
    attachCard(players[0], aura, nullptr, nullptr);
    EXPECT_EQ(legendFindings(), 0);
}

TEST_F(ContinuousValueKeysServerTest, SelfNameStatic)
{
    startGame();
    Server_Card *bird = put(players[0], QStringLiteral("Test Self Named"));
    EXPECT_EQ(nameOf(bird), QStringLiteral("Test Swan"));
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"));
    EXPECT_EQ(nameOf(bear), QStringLiteral("Test Bear"));
}

TEST_F(ContinuousValueKeysServerTest, ProtectionFromEachManaValueAmongDefined)
{
    startGame();
    put(players[0], QStringLiteral("Test Mv Lord"));
    Server_Card *two = put(players[0], QStringLiteral("Test Rock Two"));
    Server_Card *three = put(players[0], QStringLiteral("Test Rock Three"));
    put(players[1], QStringLiteral("Test Rock Five")); // not among "artifacts you control"
    const QStringList both{QStringLiteral("Protection:Card.cmcEQ2"), QStringLiteral("Protection:Card.cmcEQ3")};
    EXPECT_EQ(protectionsOf(two), both);
    EXPECT_EQ(protectionsOf(three), both);
    put(players[0], QStringLiteral("Test Bear"));
    EXPECT_EQ(protectionsOf(two), both); // a nonartifact's mana value is not counted
}

TEST_F(ContinuousValueKeysServerTest, NameReadFirstInEvalScopeDoesNotPoisonTheBaseCache)
{
    startGame();
    Server_Card *bear = put(players[1], QStringLiteral("Test Bear"));
    Server_Card *aura = put(players[0], QStringLiteral("Test Rename Aura"));
    attachCard(players[0], aura, players[1], bear);
    serverrules::BoardEvalScope scope(game, server.library);
    // A keyword-free read first: matching the aura's Affected$ builds this card's facts again while its name is
    // still unresolved, and that nested build must not leave the printed name in the keyword-reading cache.
    const rules::CardFacts printedKw = serverrules::factsOf(server.library, bear, false, false, false, nullptr, false);
    EXPECT_EQ(printedKw.name, QStringLiteral("Test Alpha"));
    EXPECT_EQ(nameOf(bear), QStringLiteral("Test Alpha"));
    EXPECT_EQ(serverrules::nameInEffect(server.library, bear), QStringLiteral("Test Alpha"));
}

} // namespace
