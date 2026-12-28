/** @file t8_191_x_binding_in_trigger_filters_test.cpp
 *  @brief t8-191: X binding in trigger filters. A SpellCast `ValidCard$` stat test against the watcher's SVar
 *         (`Card.cmcEQX` with `SVar:X:Count$CardCounters.DOOM`) is bound from the watcher when the cast is judged.
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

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

// The watchers read X from their own SVar; the spells are cast to test the comparison.
const char *kScripts[][2] = {
    {"doom", "Name:Test Doom Engine\nManaCost:1\nTypes:Artifact\n"
             "T:Mode$ SpellCast | ValidCard$ Card.cmcEQX | ValidActivatingPlayer$ You | TriggerZones$ Battlefield | "
             "Execute$ TrigGain\n"
             "SVar:X:Count$CardCounters.DOOM\n"
             "SVar:TrigGain:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"},
    {"beast", "Name:Test Power Beast\nManaCost:2 G\nTypes:Creature Beast\nPT:2/2\n"
              "T:Mode$ SpellCast | ValidCard$ Card.cmcEQX | ValidActivatingPlayer$ You | TriggerZones$ Battlefield | "
              "Execute$ TrigGain\n"
              "SVar:X:Count$CardPower\n"
              "SVar:TrigGain:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"},
    {"chalice",
     "Name:Test Charge Chalice\nManaCost:0\nTypes:Artifact\n"
     "T:Mode$ SpellCast | ValidCard$ Card.cmcEQY | ValidActivatingPlayer$ Player | TriggerZones$ Battlefield | "
     "Execute$ TrigGain\n"
     "SVar:Y:Count$CardCounters.CHARGE\n"
     "SVar:TrigGain:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"},
    {"missing", "Name:Test Missing X\nManaCost:1\nTypes:Artifact\n"
                "T:Mode$ SpellCast | ValidCard$ Card.cmcEQX | ValidActivatingPlayer$ You | TriggerZones$ Battlefield | "
                "Execute$ TrigGain\n"
                "SVar:TrigGain:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"},
    {"one", "Name:Test One Spell\nManaCost:R\nTypes:Instant\n"},
    {"two", "Name:Test Two Spell\nManaCost:1 R\nTypes:Sorcery\n"},
    {"three", "Name:Test Three Spell\nManaCost:2 R\nTypes:Sorcery\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const auto &[path, text] : kScripts) {
        Q_UNUSED(path);
        const QString name = QString::fromStdString(std::string(text))
                                 .section(QLatin1String("Name:"), 1, 1)
                                 .section(QLatin1Char('\n'), 0, 0);
        for (int i = 0; i < 8; ++i) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class T8_191XBindingTriggerFilters : public ::testing::Test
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

    void startGame(bool automate = true)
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
                          .commanderRules = false,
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
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from the library or hand to @p to (a zone name).
    static Server_Card *place(Server_Player *player, const QString &name, const char *to)
    {
        for (const char *from : {ZoneNames::DECK, ZoneNames::HAND}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int index = 0; index < cards.size(); ++index) {
                if (cards[index]->getName() != name || from == to) {
                    continue;
                }
                const QList<Server_Card *> before = zone(player, to)->getCards();
                CardToMove move;
                move.set_card_id(index); // hidden zones address a card by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0), Response::RespOk);
                for (Server_Card *card : zone(player, to)->getCards()) {
                    if (!before.contains(card)) {
                        return card;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// A client's Command_MoveCard of @p card from @p from to the same player's @p to: a cast when to is the stack.
    Response::ResponseCode moveCmd(Server_Player *player, Server_Card *card, const char *from, const char *to)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(from);
        CardToMove *item = cmd->mutable_cards_to_move()->add_card();
        item->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(to);
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    /// Draws @p name into @p player's hand and casts it.
    Response::ResponseCode cast(Server_Player *player, const QString &name)
    {
        Server_Card *card = place(player, name, ZoneNames::HAND);
        return card ? moveCmd(player, card, ZoneNames::HAND, ZoneNames::STACK) : Response::RespNameNotFound;
    }

    /// Resolves an offered trigger, so the next cast starts with an empty offer list.
    Response::ResponseCode resolveOffer(Server_Player *player, Server_Card *offer)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(offer->getId());
        GameEventStorage ges;
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static QList<Server_Card *> offers(Server_Player *player)
    {
        QList<Server_Card *> result;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                result.append(card);
            }
        }
        return result;
    }

private:
    ResponseContainer rc{0};
};

// Imminent Doom shape: `Card.cmcEQX` with X the doom counters on the watcher.
TEST_F(T8_191XBindingTriggerFilters, CounterSVarIsBoundWhenTheSpellIsCast)
{
    startGame();
    Server_Card *doom = place(players[0], "Test Doom Engine", ZoneNames::TABLE);
    ASSERT_NE(doom, nullptr);
    ASSERT_TRUE(doom->setCounterByType(QStringLiteral("DOOM"), 2));

    // Mana value 1 is not the two doom counters: no offer.
    ASSERT_EQ(cast(players[0], "Test One Spell"), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());

    // Mana value 2 matches: the watcher is offered.
    ASSERT_EQ(cast(players[0], "Test Two Spell"), Response::RespOk);
    QList<Server_Card *> offered = offers(players[0]);
    ASSERT_EQ(offered.size(), 1);
    EXPECT_EQ(offered[0]->getOfferedTriggerSource(), doom);

    // The count is read per cast, not fixed at parse time: one counter no longer matches mana value 2.
    ASSERT_EQ(resolveOffer(players[0], offered[0]), Response::RespOk);
    ASSERT_TRUE(doom->setCounterByType(QStringLiteral("DOOM"), 1));
    ASSERT_EQ(cast(players[0], "Test Two Spell"), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
    ASSERT_EQ(cast(players[0], "Test One Spell"), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1);
}

// Jackal / Pollywog shape: X is the watcher's power, read from the board.
TEST_F(T8_191XBindingTriggerFilters, PowerSVarIsBoundFromTheWatcher)
{
    startGame();
    ASSERT_NE(place(players[0], "Test Power Beast", ZoneNames::TABLE), nullptr);
    ASSERT_EQ(cast(players[0], "Test Three Spell"), Response::RespOk); // power 2, mana value 3
    EXPECT_TRUE(offers(players[0]).isEmpty());
    ASSERT_EQ(cast(players[0], "Test Two Spell"), Response::RespOk); // power 2, mana value 2
    EXPECT_EQ(offers(players[0]).size(), 1);
}

// Chalice of the Void shape: Y is bound like X.
TEST_F(T8_191XBindingTriggerFilters, YIsBoundLikeX)
{
    startGame();
    Server_Card *chalice = place(players[0], "Test Charge Chalice", ZoneNames::TABLE);
    ASSERT_NE(chalice, nullptr);
    ASSERT_TRUE(chalice->setCounterByType(QStringLiteral("CHARGE"), 3));
    ASSERT_EQ(cast(players[0], "Test Three Spell"), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1);
}

// A filter X with no countable SVar answers Unknown: never an offer on a guess.
TEST_F(T8_191XBindingTriggerFilters, MissingSVarNeverOffers)
{
    startGame();
    ASSERT_NE(place(players[0], "Test Missing X", ZoneNames::TABLE), nullptr);
    ASSERT_EQ(cast(players[0], "Test Two Spell"), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

// Automation off: nothing is offered.
TEST_F(T8_191XBindingTriggerFilters, AutomationOffOffersNothing)
{
    startGame(false);
    Server_Card *doom = place(players[0], "Test Doom Engine", ZoneNames::TABLE);
    ASSERT_NE(doom, nullptr);
    ASSERT_TRUE(doom->setCounterByType(QStringLiteral("DOOM"), 2));
    ASSERT_EQ(cast(players[0], "Test Two Spell"), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

} // namespace
