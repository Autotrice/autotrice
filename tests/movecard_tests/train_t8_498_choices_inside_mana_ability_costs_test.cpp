/** @file train_t8_498_choices_inside_mana_ability_costs_test.cpp
 *  @brief t8-498 choices inside mana ability costs: a mana ability's cost picks a permanent, and what the ability
 *         produces is read from the picked card (`Valid$ Defined.Sacrificed` / `Defined.Untapped`). The pick is asked
 *         with the colours of every candidate first, then the answer narrows them; undo puts everything back.
 *         Scripts are made-up cards in Forge syntax.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_mana.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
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
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

const char *kScripts[][2] = {
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"swamp", "Name:Swamp\nTypes:Basic Land Swamp\n"},
    {"mountain", "Name:Mountain\nTypes:Basic Land Mountain\n"},
    {"bear", "Name:Test Bear\nManaCost:G\nTypes:Creature Bear\nPT:1/1\n"},
    // Squandered Resources' shape: sacrifice a land, add one mana of a colour that land could produce.
    {"squandered", "Name:Test Squandered\nManaCost:1 B\nTypes:Enchantment\n"
                   "A:AB$ ManaReflected | Cost$ Sac<1/Land> | Valid$ Defined.Sacrificed | ReflectProperty$ Produce | "
                   "ColorOrType$ Color | SpellDescription$ Add one mana of any color that land could produce.\n"},
    // Benthic Explorers' shape: tap this, untap a tapped land an opponent controls, add a colour that land could make.
    {"benthic", "Name:Test Benthic\nManaCost:3 U\nTypes:Creature Merfolk\nPT:2/4\n"
                "A:AB$ ManaReflected | Cost$ T untapYType<1/Land.OppCtrl> | Valid$ Defined.Untapped | "
                "ReflectProperty$ Produce | ColorOrType$ Color | SpellDescription$ Add one mana of any color that "
                "land could produce.\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Squandered", "Test Benthic", "Test Bear"}) {
        for (int i = 0; i < 3; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (const char *name : {"Forest", "Swamp", "Mountain"}) {
        for (int i = 0; i < 3; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

/// The reasons a whole face is not automated (empty: it is).
QStringList supportReasons(const char *text)
{
    const rules::FaceSupport support =
        rules::checkSupport(rules::CardScript::parse(QString::fromLatin1(text)).faces[0]);
    QStringList reasons = support.vetoReasons;
    for (const rules::AbilitySupport &ability : support.abilities) {
        reasons += ability.reasons;
    }
    return reasons;
}

class ReflectPickTest : public ::testing::Test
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

    void startGame()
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
                          .automateCardEffects = true};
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
        keepAllOpeningHands(game);
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from hand or library to @p to and returns it.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() != name) {
                    continue;
                }
                const QList<Server_Card *> before = zone(player, to)->getCards();
                CardToMove move;
                move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0), Response::RespOk);
                for (Server_Card *moved : zone(player, to)->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static bool inZone(Server_Player *player, const char *zoneName, const QString &name)
    {
        for (const Server_Card *card : zone(player, zoneName)->getCards()) {
            if (card->getName() == name) {
                return true;
            }
        }
        return false;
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
    };

    static Tapped tap(Server_Player *player,
                      const Server_Card *card,
                      GameEventStorage &ges,
                      int ability = 0,
                      const QStringList &choice = {},
                      int sacrifice = -1)
    {
        Command_TapForMana cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        cmd.set_ability_index(ability);
        if (sacrifice >= 0) {
            cmd.set_sacrifice_card_id(sacrifice);
        }
        for (const QString &c : choice) {
            cmd.add_choice(c.toStdString());
        }
        ResponseContainer rc(0);
        Tapped result{player->cmdTapForMana(cmd, rc, ges), {}};
        if (auto *re = dynamic_cast<Response_TapForMana *>(rc.getResponseExtension())) {
            result.response = *re;
        }
        return result;
    }

    static Response::ResponseCode undoMana(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoMana cmd;
        ResponseContainer rc(0);
        return player->cmdUndoMana(cmd, rc, ges);
    }

    static QList<int> candidatesOf(const Tapped &asked)
    {
        QList<int> ids;
        for (const int id : asked.response.sacrifice_candidates()) {
            ids.append(id);
        }
        return ids;
    }

    static QString reasonOf(const GameEventStorage &ges, Event_GameLogNotice::NoticeType type)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == type) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return QString();
    }
};

} // namespace

// The parser accepts a reflection over the card the cost sacrifices, and only when the cost has that pick.
TEST(ReflectPickParse, DefinedSacrificedNeedsTheSacrificeCost)
{
    const auto reasons = [](const QString &cost) {
        const rules::CardScript script = rules::CardScript::parse(
            QStringLiteral("Name:R\nTypes:Enchantment\nA:AB$ ManaReflected | Cost$ %1 | Valid$ Defined.Sacrificed | "
                           "ReflectProperty$ Produce | ColorOrType$ Color\n")
                .arg(cost));
        return rules::manaAbilityReasons(script.faces[0], 0);
    };
    EXPECT_TRUE(reasons(QStringLiteral("Sac<1/Land>")).isEmpty());
    EXPECT_EQ(reasons(QStringLiteral("T")), QStringList{QStringLiteral("reflect-valid:Defined.Sacrificed")});
}

// The first pass offers every candidate land's colours; the pick then decides what is added.
TEST_F(ReflectPickTest, ColourFollowsThePickedLandAndUndoRestoresIt)
{
    startGame();
    Server_Card *squandered = put(players[0], QStringLiteral("Test Squandered"));
    Server_Card *forest = put(players[0], QStringLiteral("Forest"));
    Server_Card *swamp = put(players[0], QStringLiteral("Swamp"));
    ASSERT_NE(squandered, nullptr);
    ASSERT_NE(forest, nullptr);
    ASSERT_NE(swamp, nullptr);

    // First pass: nothing picked, so G (Forest) and B (Swamp) are provisionally offered.
    GameEventStorage ask;
    const Tapped asked = tap(players[0], squandered, ask);
    ASSERT_EQ(asked.code, Response::RespOk) << reasonOf(ask, Event_GameLogNotice::MANA_REFUSED).toStdString();
    ASSERT_TRUE(asked.response.needs_choice());
    QStringList colours;
    for (const auto &option : asked.response.detailed_options()) {
        colours << QString::fromStdString(option.mana());
    }
    EXPECT_EQ(colours, (QStringList{QStringLiteral("B"), QStringLiteral("G")}));

    // B chosen: the land pick is asked, listing both lands (only lands).
    GameEventStorage pick;
    const Tapped which = tap(players[0], squandered, pick, 0, {QStringLiteral("B")});
    ASSERT_TRUE(which.response.needs_choice());
    EXPECT_EQ(candidatesOf(which), (QList<int>{forest->getId(), swamp->getId()}));

    // The swamp pays: one black mana, and the swamp is in the graveyard.
    GameEventStorage ges;
    ASSERT_EQ(tap(players[0], squandered, ges, 0, {QStringLiteral("B")}, swamp->getId()).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], QStringLiteral("b")), 1);
    EXPECT_EQ(totalPool(players[0]), 1);
    EXPECT_TRUE(inZone(players[0], ZoneNames::GRAVE, QStringLiteral("Swamp")));
    EXPECT_TRUE(inZone(players[0], ZoneNames::TABLE, QStringLiteral("Test Squandered")));

    // One undo brings the swamp back untapped and empties the pool.
    GameEventStorage undo;
    ASSERT_EQ(undoMana(players[0], undo), Response::RespOk);
    EXPECT_TRUE(inZone(players[0], ZoneNames::TABLE, QStringLiteral("Swamp")));
    EXPECT_FALSE(inZone(players[0], ZoneNames::GRAVE, QStringLiteral("Swamp")));
    EXPECT_FALSE(zone(players[0], ZoneNames::TABLE)->getCard(swamp->getId())->getTapped());
    EXPECT_EQ(totalPool(players[0]), 0);
}

// A second land may be sacrificed after the first, each activation undoing on its own.
TEST_F(ReflectPickTest, EachActivationPicksItsOwnLand)
{
    startGame();
    Server_Card *squandered = put(players[0], QStringLiteral("Test Squandered"));
    Server_Card *forest = put(players[0], QStringLiteral("Forest"));
    Server_Card *mountain = put(players[0], QStringLiteral("Mountain"));
    ASSERT_NE(squandered, nullptr);
    ASSERT_NE(forest, nullptr);
    ASSERT_NE(mountain, nullptr);

    GameEventStorage first;
    ASSERT_EQ(tap(players[0], squandered, first, 0, {QStringLiteral("G")}, forest->getId()).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], QStringLiteral("g")), 1);
    GameEventStorage second;
    ASSERT_EQ(tap(players[0], squandered, second, 0, {QStringLiteral("R")}, mountain->getId()).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], QStringLiteral("r")), 1);
    EXPECT_TRUE(inZone(players[0], ZoneNames::GRAVE, QStringLiteral("Forest")));
    EXPECT_TRUE(inZone(players[0], ZoneNames::GRAVE, QStringLiteral("Mountain")));
}

// The parser accepts a reflection over the permanent the cost untaps, and only for `untapYType`.
TEST(ReflectPickParse, DefinedUntappedNeedsTheUntapCost)
{
    const auto reasons = [](const QString &cost) {
        const rules::CardScript script = rules::CardScript::parse(
            QStringLiteral("Name:R\nTypes:Creature Merfolk\nA:AB$ ManaReflected | Cost$ %1 | Valid$ Defined.Untapped | "
                           "ReflectProperty$ Produce | ColorOrType$ Color\n")
                .arg(cost));
        return rules::manaAbilityReasons(script.faces[0], 0);
    };
    EXPECT_TRUE(reasons(QStringLiteral("T untapYType<1/Land.OppCtrl>")).isEmpty());
    EXPECT_EQ(reasons(QStringLiteral("T tapXType<1/Land>")),
              QStringList{QStringLiteral("reflect-valid:Defined.Untapped")});
}

// The untap pick may take an opponent's tapped land; its colours are what is added, and undo taps it again.
TEST_F(ReflectPickTest, UntappingAnOpponentsLandAddsItsColour)
{
    startGame();
    Server_Card *benthic = put(players[0], QStringLiteral("Test Benthic"));
    benthic->setSummoningSick(false);
    Server_Card *forest = put(players[1], QStringLiteral("Forest"));
    Server_Card *swamp = put(players[1], QStringLiteral("Swamp"));
    ASSERT_NE(benthic, nullptr);
    ASSERT_NE(forest, nullptr);
    ASSERT_NE(swamp, nullptr);
    forest->setTapped(true);
    swamp->setTapped(true);

    // First pass: both tapped lands are candidates, so G and B are provisionally offered.
    GameEventStorage ask;
    const Tapped asked = tap(players[0], benthic, ask);
    ASSERT_EQ(asked.code, Response::RespOk) << reasonOf(ask, Event_GameLogNotice::MANA_REFUSED).toStdString();
    ASSERT_TRUE(asked.response.needs_choice());
    QStringList colours;
    for (const auto &option : asked.response.detailed_options()) {
        colours << QString::fromStdString(option.mana());
    }
    EXPECT_EQ(colours, (QStringList{QStringLiteral("B"), QStringLiteral("G")}));

    // B chosen: the untap pick lists the two tapped lands.
    GameEventStorage pick;
    const Tapped which = tap(players[0], benthic, pick, 0, {QStringLiteral("B")});
    ASSERT_TRUE(which.response.needs_choice());
    EXPECT_EQ(candidatesOf(which), (QList<int>{forest->getId(), swamp->getId()}));

    GameEventStorage ges;
    ASSERT_EQ(tap(players[0], benthic, ges, 0, {QStringLiteral("B"), QString::number(swamp->getId())}).code,
              Response::RespOk)
        << reasonOf(ges, Event_GameLogNotice::MANA_REFUSED).toStdString();
    EXPECT_EQ(pool(players[0], QStringLiteral("b")), 1);
    EXPECT_TRUE(benthic->getTapped());
    EXPECT_FALSE(swamp->getTapped()) << "the picked land was untapped";
    EXPECT_TRUE(forest->getTapped()) << "only the pick changed";

    GameEventStorage undo;
    ASSERT_EQ(undoMana(players[0], undo), Response::RespOk);
    EXPECT_FALSE(benthic->getTapped());
    EXPECT_TRUE(swamp->getTapped()) << "undo taps the untapped pick again";
    EXPECT_EQ(totalPool(players[0]), 0);
}
