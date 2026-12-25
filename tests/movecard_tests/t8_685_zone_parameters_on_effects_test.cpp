/** @file t8_685_zone_parameters_on_effects_test.cpp
 *  @brief t8-685: zone parameters on effects. Mana abilities activated from the hand or graveyard
 *         (`ActivationZone$` with a cost that exiles the card itself).
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_rules_capabilities.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QFile>
#include <QProcessEnvironment>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_create_token.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/event_set_counter.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include "game/server_rules_capabilities.h"

#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/response_card_support.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/response_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/mana_ability.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

class LowestRng : public RNG_Abstract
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
    bool hasLibrary = true;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return hasLibrary ? &library : nullptr;
    }
};

const char *kScripts[][2] = {
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"guide", "Name:Test Guide\nManaCost:2 G\nTypes:Creature Elf Spirit\nPT:2/2\n"
              "A:AB$ Mana | Cost$ ExileFromHand<1/CARDNAME> | Produced$ G | ActivationZone$ Hand\n"},
    {"lantern", "Name:Test Lantern\nManaCost:1\nTypes:Artifact\n"
                "A:AB$ Mana | Cost$ 1 ExileFromGrave<1/CARDNAME> | ActivationZone$ Graveyard | Produced$ Any\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Guide", "Test Lantern"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 25; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

QList<Event_GameLogNotice> noticesOf(const GameEventStorage &ges, Event_GameLogNotice::NoticeType type)
{
    QList<Event_GameLogNotice> result;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext) &&
            event.GetExtension(Event_GameLogNotice::ext).notice_type() == type) {
            result.append(event.GetExtension(Event_GameLogNotice::ext));
        }
    }
    return result;
}

class ZoneParametersTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        server.library.addTokenScript("rg_a_heartwood",
                                      "Name:Heartwood\nManaCost:no cost\nColors:red,green\nTypes:Artifact Heartwood\n"
                                      "A:AB$ Mana | Cost$ T | Produced$ Combo R G | Amount$ 1 | SpellDescription$ Add "
                                      "{R} or {G}.\nOracle:{T}: Add {R} or {G}.\n");
        for (int i = 0; i < 2; ++i) {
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

    void startGame(bool automate = true)
    {
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = 2,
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
                          .commanderRules = false,
                          .automateCardEffects = automate};
        game = new Server_Game(config, &room);
        ResponseContainer rc(0);
        for (auto *ui : uis) {
            game->addPlayer(ui, rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < 2; ++i) {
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
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from hand or library to the battlefield and returns it.
    static Server_Card *put(Server_Player *player, const QString &name)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, ZoneNames::TABLE)->getCards();
                    CardToMove move;
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, ZoneNames::TABLE), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, ZoneNames::TABLE)->getCards()) {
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

    static int pool(Server_Player *player, const QString &counterName)
    {
        for (const Server_Counter *c : player->getCounters()) {
            if (c->getName() == counterName) {
                return c->getCount();
            }
        }
        return -1;
    }

    static int totalPool(Server_Player *player)
    {
        int n = 0;
        for (const char *name : {"w", "u", "b", "r", "g", "x"}) {
            n += pool(player, QString::fromLatin1(name));
        }
        return n;
    }

    struct Tapped
    {
        Response::ResponseCode code;
        Response_TapForMana response;
        bool hasResponse = false;
    };

    static Tapped tap(Server_Player *player,
                      const Server_Card *card,
                      GameEventStorage &ges,
                      int ability = 0,
                      const QStringList &choice = {})
    {
        Command_TapForMana cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        cmd.set_ability_index(ability);
        for (const QString &c : choice) {
            cmd.add_choice(c.toStdString());
        }
        ResponseContainer rc(0);
        Tapped result;
        result.code = player->cmdTapForMana(cmd, rc, ges);
        if (auto *re = dynamic_cast<Response_TapForMana *>(rc.getResponseExtension())) {
            result.response = *re;
            result.hasResponse = true;
        }
        return result;
    }

    static Response::ResponseCode undoMana(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoMana cmd;
        ResponseContainer rc(0);
        return player->cmdUndoMana(cmd, rc, ges);
    }

    static QString reasonOf(const GameEventStorage &ges, Event_GameLogNotice::NoticeType type)
    {
        const auto notices = noticesOf(ges, type);
        return notices.isEmpty() ? QString() : QString::fromStdString(notices.first().reason());
    }
};


class HandManaTest : public ZoneParametersTest
{
protected:
    /// The card called @p name, moved to @p zoneName from the hand or the library.
    Server_Card *cardIn(const char *zoneName, const QString &name)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(players[0], from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() != name) {
                    continue;
                }
                if (qstrcmp(from, zoneName) == 0) {
                    return cards[i];
                }
                const int id = qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId();
                const QList<Server_Card *> before = zone(players[0], zoneName)->getCards();
                CardToMove move;
                move.set_card_id(id);
                GameEventStorage ges;
                EXPECT_EQ(players[0]->moveCard(ges, zone(players[0], from), {&move}, zone(players[0], zoneName), 0, 0),
                          Response::RespOk);
                for (Server_Card *moved : zone(players[0], zoneName)->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    Response::ResponseCode tapFrom(int cardId, const char *zoneName, const QStringList &choice = {})
    {
        Command_TapForMana cmd;
        cmd.set_card_id(cardId);
        cmd.set_ability_index(0);
        if (zoneName) {
            cmd.set_zone(zoneName);
        }
        for (const QString &c : choice) {
            cmd.add_choice(c.toStdString());
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        return players[0]->cmdTapForMana(cmd, rc, ges);
    }

    bool inZone(const char *zoneName, const QString &name)
    {
        for (const Server_Card *c : zone(players[0], zoneName)->getCards()) {
            if (c->getName() == name) {
                return true;
            }
        }
        return false;
    }
};

TEST_F(HandManaTest, ExilesTheCardFromHandForManaAndUndoPutsItBack)
{
    startGame();
    Server_Card *guide = cardIn(ZoneNames::HAND, QStringLiteral("Test Guide"));
    ASSERT_NE(guide, nullptr);
    const int id = guide->getId();
    const int slot = int(zone(players[0], ZoneNames::HAND)->getCards().indexOf(guide));
    const int before = pool(players[0], QStringLiteral("g"));

    ASSERT_EQ(tapFrom(id, ZoneNames::HAND), Response::RespOk);
    EXPECT_EQ(pool(players[0], QStringLiteral("g")), before + 1);
    EXPECT_TRUE(inZone(ZoneNames::EXILE, QStringLiteral("Test Guide")));
    EXPECT_FALSE(inZone(ZoneNames::HAND, QStringLiteral("Test Guide")));

    GameEventStorage ges;
    ASSERT_EQ(undoMana(players[0], ges), Response::RespOk);
    EXPECT_EQ(pool(players[0], QStringLiteral("g")), before);
    EXPECT_FALSE(inZone(ZoneNames::EXILE, QStringLiteral("Test Guide")));
    const QList<Server_Card *> hand = zone(players[0], ZoneNames::HAND)->getCards();
    ASSERT_GT(hand.size(), slot);
    EXPECT_EQ(hand[slot]->getName(), QStringLiteral("Test Guide"));
}

TEST_F(HandManaTest, TheAbilityListNamesTheZoneToTapFrom)
{
    Response_CardSupport guide;
    ASSERT_TRUE(serverrules::describeCardSupport(&server.library, QStringLiteral("Test Guide"), QString(), guide));
    ASSERT_EQ(guide.abilities_size(), 1);
    EXPECT_TRUE(guide.abilities(0).is_mana_ability());
    EXPECT_EQ(guide.abilities(0).zone(), std::string(ZoneNames::HAND));

    Response_CardSupport lantern;
    ASSERT_TRUE(serverrules::describeCardSupport(&server.library, QStringLiteral("Test Lantern"), QString(), lantern));
    ASSERT_EQ(lantern.abilities_size(), 1);
    EXPECT_EQ(lantern.abilities(0).zone(), std::string(ZoneNames::GRAVE));
}

TEST_F(HandManaTest, AHandAbilityIsNotOfferedOnTheBattlefield)
{
    startGame();
    Server_Card *guide = cardIn(ZoneNames::TABLE, QStringLiteral("Test Guide"));
    ASSERT_NE(guide, nullptr);
    const int before = pool(players[0], QStringLiteral("g"));
    EXPECT_NE(tapFrom(guide->getId(), nullptr), Response::RespOk);
    EXPECT_EQ(pool(players[0], QStringLiteral("g")), before);
    EXPECT_TRUE(inZone(ZoneNames::TABLE, QStringLiteral("Test Guide")));
}

TEST_F(HandManaTest, ALandInHandMakesNoMana)
{
    startGame();
    Server_Card *forest = cardIn(ZoneNames::HAND, QStringLiteral("Forest"));
    ASSERT_NE(forest, nullptr);
    const int before = pool(players[0], QStringLiteral("g"));
    EXPECT_NE(tapFrom(forest->getId(), ZoneNames::HAND), Response::RespOk);
    EXPECT_EQ(pool(players[0], QStringLiteral("g")), before);
}

TEST_F(HandManaTest, OtherZonesAreRefused)
{
    startGame();
    Server_Card *guide = cardIn(ZoneNames::EXILE, QStringLiteral("Test Guide"));
    ASSERT_NE(guide, nullptr);
    EXPECT_NE(tapFrom(guide->getId(), ZoneNames::EXILE), Response::RespOk);
}

TEST_F(HandManaTest, GraveyardAbilityPaysItsManaCostExilesTheCardAndUndoes)
{
    startGame();
    Server_Card *lantern = cardIn(ZoneNames::GRAVE, QStringLiteral("Test Lantern"));
    ASSERT_NE(lantern, nullptr);
    const int id = lantern->getId();
    Server_Card *forest = cardIn(ZoneNames::TABLE, QStringLiteral("Forest"));
    ASSERT_NE(forest, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(tap(players[0], forest, ges).code, Response::RespOk);
    const int green = pool(players[0], QStringLiteral("g"));

    ASSERT_EQ(tapFrom(id, ZoneNames::GRAVE, {QStringLiteral("U")}), Response::RespOk);
    EXPECT_EQ(pool(players[0], QStringLiteral("u")), 1);
    EXPECT_EQ(pool(players[0], QStringLiteral("g")), green - 1);
    EXPECT_TRUE(inZone(ZoneNames::EXILE, QStringLiteral("Test Lantern")));

    ASSERT_EQ(undoMana(players[0], ges), Response::RespOk);
    EXPECT_EQ(pool(players[0], QStringLiteral("u")), 0);
    EXPECT_EQ(pool(players[0], QStringLiteral("g")), green);
    EXPECT_TRUE(inZone(ZoneNames::GRAVE, QStringLiteral("Test Lantern")));
}

/// The real scripts this slice clears (skipped without FORGE_CARDSFOLDER).
TEST(ZoneParametersRealCards, HandAndGraveyardManaAbilitiesParse)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    if (folder.isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    const std::pair<const char *, const char *> cards[] = {{"e/elvish_spirit_guide.txt", "Hand"},
                                                           {"s/simian_spirit_guide.txt", "Hand"},
                                                           {"j/jack_o_lantern.txt", "Graveyard"}};
    for (const auto &[path, from] : cards) {
        QFile file(folder + "/" + path);
        ASSERT_TRUE(file.open(QIODevice::ReadOnly)) << path;
        const rules::CardScript script = rules::CardScript::parse(QString::fromUtf8(file.readAll()));
        ASSERT_FALSE(script.faces.isEmpty()) << path;
        const QList<rules::ManaAbility> abilities = rules::manaAbilities(script.faces[0]);
        ASSERT_GE(abilities.size(), 1) << path;
        EXPECT_EQ(abilities[0].activationZone, QString::fromLatin1(from)) << path;
        EXPECT_TRUE(abilities[0].isSupported()) << abilities[0].unsupported.join(' ').toStdString();
        // The whole face parses: nothing else keeps the card manual.
        const rules::FaceSupport support = rules::checkSupport(script.faces[0]);
        EXPECT_FALSE(support.vetoed) << path << ": " << support.vetoReasons.join(' ').toStdString();
        for (const rules::AbilitySupport &ability : support.abilities) {
            EXPECT_TRUE(ability.supported) << path << ": " << ability.reasons.join(' ').toStdString();
        }
    }
}

/// An ActivationZone that the cost does not match stays refused.
TEST(ZoneParametersRealCards, UnmatchedActivationZonesStayRefused)
{
    const rules::CardScript script = rules::CardScript::parse(
        "Name:Odd Zone\nTypes:Artifact\nA:AB$ Mana | Cost$ T | ActivationZone$ Hand | Produced$ G\n");
    const QList<rules::ManaAbility> abilities = rules::manaAbilities(script.faces[0]);
    ASSERT_EQ(abilities.size(), 1);
    EXPECT_FALSE(abilities[0].isSupported());
}

} // namespace
