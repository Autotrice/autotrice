#include "game/effect_handler.h"
#include "game/effects/resolve_arms.h"
#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:3/3\n"},
    {"rock", "Name:Test Rock\nManaCost:2\nTypes:Artifact\n"},
    {"leaf", "Name:Test Leaf\nManaCost:1\nTypes:Artifact\n"},
    {"grove", "Name:Test Grove\nTypes:Land\n"},
    {"wheel", "Name:Test Wheel\nManaCost:G W\nTypes:Enchantment\nR:Event$ Moved | ActiveZones$ Battlefield | "
              "Destination$ Graveyard | ValidCard$ Card.!token+OwnedBy Player.EnchantedBy | ReplaceWith$ "
              "Reveal\nSVar:Reveal:DB$ ChangeZone | Hidden$ True | Origin$ All | Destination$ Library | Defined$ "
              "ReplacedCard | LibraryPosition$ -1 | Reveal$ True | Shuffle$ False\n"},
    {"thorns", "Name:Test Thorns\nManaCost:4 G G\nTypes:Sorcery\nA:SP$ Destroy | ValidTgts$ Artifact | "
               "SubAbility$ DBLand\nSVar:DBLand:DB$ Destroy | ValidTgts$ Land\n"},
    {"rest", "Name:Test Rest\nManaCost:1 W\nTypes:Enchantment\nR:Event$ Moved | ActiveZones$ Battlefield | "
             "Destination$ Graveyard | ValidCard$ Card | ReplaceWith$ Exile\nSVar:Exile:DB$ ChangeZone | Hidden$ "
             "True | Origin$ All | Destination$ Exile | Defined$ ReplacedCard\n"},
    {"zombie", "Name:Test Zombie\nManaCost:3 B\nTypes:Creature Zombie\nPT:3/2\nR:Event$ Moved | ActiveZones$ "
               "Battlefield | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Card.Self | ReplaceWith$ "
               "ToTop\nSVar:ToTop:DB$ ChangeZone | Origin$ Battlefield | Destination$ Library | LibraryPosition$ 0 | "
               "Defined$ ReplacedCard\n"},
    {"last", "Name:Test Last Stand\nManaCost:1 B\nTypes:Sorcery\nA:SP$ Destroy | ValidTgts$ Creature | "
             "SubAbility$ DBGain\nSVar:DBGain:DB$ GainLife | LifeAmount$ 2 | ConditionPresent$ Creature | "
             "ConditionCompare$ EQ0\n"},
    {"decree", "Name:Test Decree\nManaCost:6 B B\nTypes:Sorcery\nA:SP$ DestroyAll | ValidCards$ Creature | "
               "RememberDestroyed$ True | SubAbility$ DBDraw\nSVar:DBDraw:DB$ Draw | NumCards$ X | SubAbility$ "
               "DBCleanup\nSVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\nSVar:X:Remembered$Amount\n"},
    {"grind", "Name:Test Grind\nManaCost:2 B\nTypes:Sorcery\nA:SP$ Destroy | ValidTgts$ Creature | SubAbility$ "
              "DBMill\nSVar:DBMill:DB$ Mill | NumCards$ 2\n"},
    {"mangle", "Name:Test Mangle\nManaCost:5 B\nTypes:Sorcery\nA:SP$ Sacrifice | Defined$ Opponent | SacValid$ "
               "Creature | SubAbility$ DBDiscard\nSVar:DBDiscard:DB$ Discard | Defined$ Opponent | NumCards$ 1 | "
               "Mode$ TgtChoose | SubAbility$ DBLose\nSVar:DBLose:DB$ LoseLife | Defined$ Opponent | LifeAmount$ "
               "4\n"},
    {"steal", "Name:Test Steal\nManaCost:3 U\nTypes:Sorcery\nA:SP$ GainControl | ValidTgts$ Creature\n"},
    {"tuck", "Name:Test Tuck\nManaCost:2 U\nTypes:Sorcery\nA:SP$ ChangeZone | ValidTgts$ Creature | Origin$ "
             "Battlefield | Destination$ Library | LibraryPosition$ 0\n"},
    {"doom", "Name:Test Doom\nManaCost:B\nTypes:Sorcery\nA:SP$ Animate | ValidTgts$ Creature | Power$ 4 | "
             "Toughness$ 4 | Duration$ Permanent | AtEOT$ Destroy\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 4; ++i) {
        for (const auto &script : kScripts) {
            // The deck names the card, not the script key: "Name:..." is its first line.
            const QString text = QString::fromUtf8(script[1]);
            const QString name = text.mid(5, text.indexOf(QLatin1Char('\n')) - 5);
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class RedirectFixture : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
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

    void startGame()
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
                          .automateCardEffects = true};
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

    /// Moves the first card called @p name from the library to @p zone.
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                Server_Card *card = cards[i];
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                return card; // not the last of the zone: an undone spell can be back on the stack
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, Server_ArrowTarget *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        if (const auto *card = dynamic_cast<Server_Card *>(target)) {
            cmd.set_target_player_id(card->getZone()->getPlayer()->getPlayerId());
            cmd.set_target_zone(card->getZone()->getName().toStdString());
            cmd.set_target_card_id(card->getId());
        } else {
            cmd.set_target_player_id(dynamic_cast<Server_Player *>(target)->getPlayerId());
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static int count(Server_Player *player, const char *zone, const QString &name)
    {
        int n = 0;
        for (const Server_Card *card : player->getZones().value(zone)->getCards()) {
            n += card->getName() == name ? 1 : 0;
        }
        return n;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static QString refusalOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }
};

/// #3061: a card a graveyard replacement sends elsewhere leaves with the effect that moves it, not at the end of the
/// resolve, so the later effects of the same spell see the board without it. Player 0 casts.
class RedirectInPlaceTest : public RedirectFixture
{
protected:
    static QStringList names(Server_Player *player, const char *zone)
    {
        QStringList list;
        for (const Server_Card *card : player->getZones().value(zone)->getCards()) {
            list.append(card->getName());
        }
        return list;
    }

    /// Every zone of every player, the libraries in order, and the life totals.
    QStringList snapshot() const
    {
        QStringList lines;
        for (Server_Player *p : players) {
            for (const char *zone : {ZoneNames::TABLE, ZoneNames::GRAVE, ZoneNames::EXILE, ZoneNames::HAND}) {
                QStringList cards = names(p, zone);
                cards.sort();
                lines.append(cards.join(QLatin1Char(',')));
            }
            lines.append(names(p, ZoneNames::DECK).join(QLatin1Char(',')));
            lines.append(QString::number(p->getLifeTotal()));
        }
        return lines;
    }

    void cast(const QString &name, Server_Card *target = nullptr, Server_Card *secondTarget = nullptr)
    {
        GameEventStorage ges;
        spell = put(players[0], name, ZoneNames::STACK);
        ASSERT_NE(spell, nullptr);
        if (target) {
            ASSERT_EQ(arrow(players[0], spell, target), Response::RespOk);
        }
        if (secondTarget) {
            ASSERT_EQ(arrow(players[0], spell, secondTarget), Response::RespOk);
        }
        before = snapshot();
        ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    }

    void undoRestoresEverything()
    {
        ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
        EXPECT_EQ(snapshot(), before);
    }

    /// Answers the open question with the card called @p name.
    Response::ResponseCode pick(Server_Player *player, const QString &name)
    {
        const PendingResolve *pending = game->getPendingResolve();
        if (!pending) {
            ADD_FAILURE() << "no question is open";
            return Response::RespContextError;
        }
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_PromptResponse::ext);
        cmd->set_prompt_id(pending->promptId);
        Server_CardZone *hand = player->getZones().value(ZoneNames::HAND);
        for (int i = 0; i < pending->spec.options.size(); ++i) {
            const Server_Card *card = hand->getCard(pending->spec.options[i].cardId);
            if (card && card->getName() == name) {
                cmd->add_option(i);
                ResponseContainer rc(0);
                GameEventStorage ges;
                return player->processGameCommand(command, rc, ges);
            }
        }
        ADD_FAILURE() << name.toStdString() << " is not an option";
        return Response::RespContextError;
    }

    Server_Card *spell = nullptr;
    QStringList before;
};

/// The example of the issue, with and without the replacement.
TEST_F(RedirectInPlaceTest, ALaterConditionSeesTheBoardWithoutTheExiledCard)
{
    startGame();
    for (const bool exiled : {false, true}) {
        if (exiled) {
            ASSERT_NE(put(players[2], "Test Rest", ZoneNames::TABLE), nullptr);
        }
        Server_Card *bear = exiled ? nullptr : put(players[1], "Test Bear", ZoneNames::TABLE);
        for (Server_Card *each : players[1]->getZones().value(ZoneNames::TABLE)->getCards()) {
            bear = each;
        }
        ASSERT_NE(bear, nullptr);
        const int life = players[0]->getLifeTotal();
        ASSERT_NO_FATAL_FAILURE(cast("Test Last Stand", bear));
        EXPECT_EQ(count(players[1], exiled ? ZoneNames::EXILE : ZoneNames::GRAVE, "Test Bear"), 1);
        EXPECT_EQ(players[0]->getLifeTotal(), life + 2) << "no creature is left, exiled " << exiled;
        ASSERT_NO_FATAL_FAILURE(undoRestoresEverything());
    }
}

TEST_F(RedirectInPlaceTest, AnotherCreatureStillStopsTheLaterEffect)
{
    startGame();
    ASSERT_NE(put(players[2], "Test Rest", ZoneNames::TABLE), nullptr);
    ASSERT_NE(put(players[2], "Test Bear", ZoneNames::TABLE), nullptr);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    const int life = players[0]->getLifeTotal();
    ASSERT_NO_FATAL_FAILURE(cast("Test Last Stand", bear));
    EXPECT_EQ(count(players[1], ZoneNames::EXILE, "Test Bear"), 1);
    EXPECT_EQ(players[0]->getLifeTotal(), life);
    ASSERT_NO_FATAL_FAILURE(undoRestoresEverything());
}

/// Decree of Pain with your own Gravebane Zombie: it goes on top of the library first, so the draw takes it.
TEST_F(RedirectInPlaceTest, ACardPutOnTopOfTheLibraryIsDrawn)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Zombie", ZoneNames::TABLE), nullptr);
    ASSERT_NE(put(players[1], "Test Bear", ZoneNames::TABLE), nullptr);
    ASSERT_NO_FATAL_FAILURE(cast("Test Decree"));
    ASSERT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(names(players[0], ZoneNames::HAND).size(), 2) << "one card for each destroyed creature";
    EXPECT_EQ(count(players[0], ZoneNames::HAND, "Test Zombie"), 1);
    EXPECT_TRUE(names(players[0], ZoneNames::TABLE).isEmpty());
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Bear"), 1);
    ASSERT_NO_FATAL_FAILURE(undoRestoresEverything());
}

TEST_F(RedirectInPlaceTest, ACardPutOnTopOfTheLibraryIsMilled)
{
    startGame();
    Server_Card *zombie = put(players[0], "Test Zombie", ZoneNames::TABLE);
    ASSERT_NO_FATAL_FAILURE(cast("Test Grind", zombie));
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Zombie"), 1);
    EXPECT_EQ(names(players[0], ZoneNames::GRAVE).size(), 3) << "two milled cards and the spell";
    ASSERT_NO_FATAL_FAILURE(undoRestoresEverything());
}

/// Dusk Mangler with Rest in Peace: every sacrifice is redirected, and so is the discard after it.
TEST_F(RedirectInPlaceTest, ARedirectedSacrificeIsFollowedByTheDiscard)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Rest", ZoneNames::TABLE), nullptr);
    const int life = players[1]->getLifeTotal();
    for (Server_Player *opponent : {players[1], players[2]}) {
        ASSERT_NE(put(opponent, "Test Bear", ZoneNames::TABLE), nullptr);
        ASSERT_NE(put(opponent, "Test Rock", ZoneNames::HAND), nullptr);
        ASSERT_NE(put(opponent, "Test Leaf", ZoneNames::HAND), nullptr);
    }
    ASSERT_NO_FATAL_FAILURE(cast("Test Mangle"));
    ASSERT_EQ(pick(players[1], "Test Rock"), Response::RespOk);
    ASSERT_EQ(pick(players[2], "Test Rock"), Response::RespOk);
    ASSERT_EQ(game->getPendingResolve(), nullptr);
    for (Server_Player *opponent : {players[1], players[2]}) {
        QStringList exiled = names(opponent, ZoneNames::EXILE);
        exiled.sort();
        EXPECT_EQ(exiled, (QStringList{"Test Bear", "Test Rock"}));
        EXPECT_EQ(names(opponent, ZoneNames::HAND), QStringList{"Test Leaf"});
        EXPECT_TRUE(names(opponent, ZoneNames::GRAVE).isEmpty());
        EXPECT_EQ(opponent->getLifeTotal(), life - 4);
    }
    ASSERT_NO_FATAL_FAILURE(undoRestoresEverything());
}

/// Rain of Thorns against a player enchanted by Wheel of Sun and Moon: each destroyed card goes to the bottom of the
/// library with its own effect, so the first one is no longer the last card there.
TEST_F(RedirectInPlaceTest, TwoEffectsEachPutACardOnTheBottomOfOneLibrary)
{
    startGame();
    Server_Card *wheel = put(players[0], "Test Wheel", ZoneNames::TABLE);
    ASSERT_NE(wheel, nullptr);
    wheel->setEnchantedPlayerId(players[1]->getPlayerId());
    Server_Card *rock = put(players[1], "Test Rock", ZoneNames::TABLE);
    Server_Card *grove = put(players[1], "Test Grove", ZoneNames::TABLE);
    ASSERT_NO_FATAL_FAILURE(cast("Test Thorns", rock, grove));
    ASSERT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(names(players[1], ZoneNames::TABLE).isEmpty());
    EXPECT_EQ(names(players[1], ZoneNames::DECK).mid(names(players[1], ZoneNames::DECK).size() - 2),
              (QStringList{"Test Rock", "Test Grove"}));
    ASSERT_NO_FATAL_FAILURE(undoRestoresEverything());
}

/// The library still holds other cards of that name: only the card that was put there counts.
TEST_F(RedirectInPlaceTest, UndoIsRefusedOnceACardHasLeftTheLibrary)
{
    startGame();
    Server_Card *wheel = put(players[0], "Test Wheel", ZoneNames::TABLE);
    ASSERT_NE(wheel, nullptr);
    wheel->setEnchantedPlayerId(players[1]->getPlayerId());
    Server_Card *rock = put(players[1], "Test Rock", ZoneNames::TABLE);
    Server_Card *grove = put(players[1], "Test Grove", ZoneNames::TABLE);
    ASSERT_NO_FATAL_FAILURE(cast("Test Thorns", rock, grove));
    Server_CardZone *deck = players[1]->getZones().value(ZoneNames::DECK);
    CardToMove move;
    move.set_card_id(int(deck->getCards().indexOf(rock))); // the library addresses cards by position
    GameEventStorage ges;
    ASSERT_EQ(players[1]->moveCard(ges, deck, {&move}, players[1]->getZones().value(ZoneNames::HAND), 0, 0),
              Response::RespOk);
    ASSERT_GT(count(players[1], ZoneNames::DECK, "Test Rock"), 0);
    const QStringList after = snapshot();
    EXPECT_NE(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(snapshot(), after);
}

/// A stolen card gets a new id on its way to its owner's library: undo has to know that one. Both players start with
/// equal ids, so another card is stolen first: else the new id would happen to be the old one.
TEST_F(RedirectInPlaceTest, AStolenCardPutIntoItsOwnersLibraryComesBack)
{
    startGame();
    ASSERT_NO_FATAL_FAILURE(cast("Test Steal", put(players[1], "Test Zombie", ZoneNames::TABLE)));
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NO_FATAL_FAILURE(cast("Test Steal", bear));
    ASSERT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 1);
    const int stolenId = bear->getId();
    ASSERT_NO_FATAL_FAILURE(cast("Test Tuck", bear));
    EXPECT_NE(bear->getId(), stolenId);
    EXPECT_EQ(names(players[0], ZoneNames::TABLE), QStringList{"Test Zombie"});
    EXPECT_EQ(names(players[1], ZoneNames::DECK).value(0), QString("Test Bear"));
    ASSERT_NO_FATAL_FAILURE(undoRestoresEverything());
}

/// The same for a stolen card the end step destroys and its own replacement puts on top of the library.
TEST_F(RedirectInPlaceTest, AStolenCardTheEndStepPutsIntoItsOwnersLibraryComesBack)
{
    startGame();
    ASSERT_NO_FATAL_FAILURE(cast("Test Steal", put(players[1], "Test Bear", ZoneNames::TABLE)));
    Server_Card *zombie = put(players[1], "Test Zombie", ZoneNames::TABLE);
    ASSERT_NO_FATAL_FAILURE(cast("Test Steal", zombie));
    ASSERT_NO_FATAL_FAILURE(cast("Test Doom", zombie));
    ASSERT_EQ(count(players[0], ZoneNames::TABLE, "Test Zombie"), 1);
    before = snapshot();
    const int stolenId = zombie->getId();
    game->setActivePhase(10); // the end step
    EXPECT_NE(zombie->getId(), stolenId);
    EXPECT_EQ(names(players[0], ZoneNames::TABLE), QStringList{"Test Bear"});
    EXPECT_EQ(names(players[1], ZoneNames::DECK).value(0), QString("Test Zombie"));
    ASSERT_NO_FATAL_FAILURE(undoRestoresEverything());
}

} // namespace
