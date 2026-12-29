// STORIED (Condition$ EnduringStory): three or more artifacts, legendaries and/or Sagas a player controls give them an
// enduring story for the rest of the game. The game latches it after each command, an undo puts it back, and a board
// that dropped below three keeps answering true. A game that never latched answers false; one that tracks no latch
// stays Unknown (manual). Made-up cards.

#include "game/effect_handler.h"
#include "game/effects/resolve_arms.h"
#include "game/game_config.h"
#include "game/game_state_snapshot.h"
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
    {"rock", "Name:Test Rock\nManaCost:2\nTypes:Artifact\n"},
    {"king", "Name:Test King\nManaCost:2\nTypes:Legendary Creature Dwarf\nPT:1/1\n"},
    {"story",
     "Name:Test Story\nManaCost:1\nTypes:Sorcery\nA:SP$ GainLife | LifeAmount$ 5 | Condition$ EnduringStory\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:3/3\n"},
    {"loremaster",
     "Name:Test Loremaster\nManaCost:3 R R\nTypes:Legendary Creature Dwarf Bard\nPT:4/4\nK:Storied\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self,Dwarf.Other+YouCtrl | "
     "TriggerZones$ Battlefield | Execute$ TrigDiscard | OptionalDecider$ You\n"
     "SVar:TrigDiscard:DB$ Discard | Mode$ Hand | Defined$ You | SubAbility$ DBDraw | RememberDiscarded$ True\n"
     "SVar:DBDraw:DB$ Draw | NumCards$ X | SubAbility$ DBDamage\n"
     "SVar:DBDamage:DB$ DealDamage | NumDmg$ X | Defined$ Player.Opponent | Condition$ EnduringStory | "
     "SubAbility$ DBCleanup\n"
     "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
     "SVar:X:Remembered$Amount\n"},
    {"bard", "Name:Test Bard\nManaCost:1\nTypes:Creature Dwarf\nPT:1/1\n"
             "S:Mode$ Continuous | AffectedDefined$ Self | AddPower$ 2 | AddToughness$ 2 | "
             "Condition$ EnduringStory\n"},
    {"doubler", "Name:Test Doubler\nManaCost:2\nTypes:Enchantment\n"
                "S:Mode$ Panharmonicon | ValidCard$ Permanent.YouCtrl | Condition$ EnduringStory\n"},
    {"charm", "Name:Test Charm\nManaCost:1\nTypes:Enchantment\n"
              "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
              "Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"surge", "Name:Test Surge\nManaCost:1\nTypes:Sorcery\n"
              "A:SP$ GainLife | LifeAmount$ 5 | SubAbility$ DBMore\n"
              "SVar:DBMore:DB$ GainLife | LifeAmount$ 1 | Condition$ EnduringStory | ConditionLifeTotal$ You | "
              "ConditionLifeAmount$ GE45\n"},
};

/// A card the server has no script for, so its types are unread.
const char *kUnscripted = "Test Mystery";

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
        deck.addCard(QString::fromLatin1(kUnscripted), "main");
    }
    return deck.writeToString_Native().toStdString();
}

int lifeOf(Server_Player *player)
{
    return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
}

class StoriedLatchTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};
    QString lastRefusal;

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

    /// Runs @p command the way a client's does: state-based checks, offered triggers and the undo entry included.
    Response::ResponseCode run(Server_Player *player, const GameCommand &command)
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        lastRefusal = refusalOf(ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode playFromHand(Server_Player *player, const Server_Card *card)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_x(0);
        cmd->set_y(0);
        return run(player, command);
    }

    Response::ResponseCode undo(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        return run(player, command);
    }

    static Server_Card *offeredTrigger(Server_Player *player)
    {
        for (Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                return card;
            }
        }
        return nullptr;
    }

    static int handSize(Server_Player *player)
    {
        return player->getZones().value(ZoneNames::HAND)->getCards().size();
    }

    static void leave(Server_Player *player, const Server_Card *card)
    {
        CardToMove move;
        move.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(player->moveCard(ges, player->getZones().value(ZoneNames::TABLE), {&move},
                                   player->getZones().value(ZoneNames::GRAVE), 0, 0),
                  Response::RespOk);
    }

    void recompute()
    {
        GameEventStorage ges;
        game->recomputeStatics(ges);
        ges.sendToGame(game);
    }

    /// Plays a fresh Test Charm and returns how many times its enters trigger was offered.
    int charmOffers(Server_Player *player)
    {
        const auto offers = [player] {
            int n = 0;
            for (const Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
                n += card->isOfferedTrigger() ? card->getOfferCount() : 0;
            }
            return n;
        };
        const int before = offers();
        Server_Card *charm = put(player, "Test Charm", ZoneNames::HAND);
        EXPECT_NE(charm, nullptr);
        if (charm) {
            EXPECT_EQ(playFromHand(player, charm), Response::RespOk);
        }
        return offers() - before;
    }

    /// The enters trigger of a Balin-shaped creature, resolved after the other permanents have left.
    void resolveLoremaster(int artifacts, bool expectStory)
    {
        startGame();
        QList<Server_Card *> rocks;
        for (int i = 0; i < artifacts; ++i) {
            rocks.append(put(players[0], "Test Rock", ZoneNames::TABLE));
        }
        put(players[0], "Test Bear", ZoneNames::HAND);
        put(players[0], "Test Bear", ZoneNames::HAND);
        Server_Card *loremaster = put(players[0], "Test Loremaster", ZoneNames::HAND);
        ASSERT_NE(loremaster, nullptr);
        ASSERT_EQ(playFromHand(players[0], loremaster), Response::RespOk);
        ASSERT_EQ(game->hasEnduringStory(0), std::optional<bool>(expectStory));
        Server_Card *trigger = offeredTrigger(players[0]);
        ASSERT_NE(trigger, nullptr);
        for (Server_Card *rock : rocks) {
            leave(players[0], rock);
        }
        const int discarded = handSize(players[0]);
        ASSERT_GT(discarded, 0);
        const int graveBefore = players[0]->getZones().value(ZoneNames::GRAVE)->getCards().size();

        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(trigger->getId());
        ASSERT_EQ(run(players[0], command), Response::RespOk) << lastRefusal.toStdString();
        EXPECT_EQ(players[0]->getZones().value(ZoneNames::GRAVE)->getCards().size(), graveBefore + discarded);
        EXPECT_EQ(handSize(players[0]), discarded);
        const int damage = expectStory ? discarded : 0;
        EXPECT_EQ(lifeOf(players[0]), 40);
        EXPECT_EQ(lifeOf(players[1]), 40 - damage);
        EXPECT_EQ(lifeOf(players[2]), 40 - damage);

        ASSERT_EQ(undo(players[0]), Response::RespOk);
        EXPECT_EQ(lifeOf(players[1]), 40);
        EXPECT_EQ(lifeOf(players[2]), 40);
        EXPECT_EQ(players[0]->getZones().value(ZoneNames::GRAVE)->getCards().size(), graveBefore);
        EXPECT_EQ(game->hasEnduringStory(0), std::optional<bool>(expectStory)) << "latched before the resolve";
    }

    /// Puts @p name on @p caster's stack, points it at @p target and resolves it.
    Response::ResponseCode
    castAt(Server_Player *caster, const QString &name, Server_ArrowTarget *target, GameEventStorage &ges)
    {
        Server_Card *spell = put(caster, name, ZoneNames::STACK);
        EXPECT_NE(spell, nullptr);
        if (!spell) {
            return Response::RespInvalidData;
        }
        EXPECT_EQ(arrow(caster, spell, target), Response::RespOk);
        return resolve(caster, spell, ges);
    }
};

TEST_F(StoriedLatchTest, TheLatchHoldsAfterTheBoardShrinksAndNeverSetMeansFalse)
{
    startGame();
    EXPECT_EQ(game->hasEnduringStory(0), std::optional<bool>(false)) << "a tracked game that never latched";
    Server_Card *rocks[3] = {put(players[0], "Test Rock", ZoneNames::TABLE),
                             put(players[0], "Test Rock", ZoneNames::TABLE),
                             put(players[0], "Test King", ZoneNames::TABLE)};
    GameEventStorage ges;
    // Every command ends with this check (the dispatcher runs it; these tests call the pieces themselves).
    game->applyAdvisorySbas(ges);
    ASSERT_EQ(castAt(players[0], "Test Story", players[0], ges), Response::RespOk);
    EXPECT_EQ(game->hasEnduringStory(0), std::optional<bool>(true));
    EXPECT_EQ(game->hasEnduringStory(1), std::optional<bool>(false));
    EXPECT_EQ(lifeOf(players[0]), 45) << "three on the board proves the story";

    // Two of them leave: the board is below three but the story stays.
    for (int i = 0; i < 2; ++i) {
        Server_CardZone *table = players[0]->getZones().value(ZoneNames::TABLE);
        Server_CardZone *grave = players[0]->getZones().value(ZoneNames::GRAVE);
        CardToMove move;
        move.set_card_id(rocks[i]->getId());
        GameEventStorage moveGes;
        ASSERT_EQ(players[0]->moveCard(moveGes, table, {&move}, grave, 0, 0), Response::RespOk);
    }
    GameEventStorage ges2;
    game->applyAdvisorySbas(ges2);
    const Response::ResponseCode second = castAt(players[0], "Test Story", players[0], ges2);
    ASSERT_EQ(second, Response::RespOk);
    EXPECT_EQ(refusalOf(ges2), QString());
    EXPECT_EQ(lifeOf(players[0]), 50) << "the condition still runs with only one on the board";

    // Another player with two permanents never had it: the condition is false, the spell does nothing.
    put(players[1], "Test Rock", ZoneNames::TABLE);
    GameEventStorage ges3;
    game->applyAdvisorySbas(ges3);
    ASSERT_EQ(castAt(players[1], "Test Story", players[1], ges3), Response::RespOk);
    EXPECT_EQ(lifeOf(players[1]), 40) << "no enduring story: the gain is skipped";
}

TEST_F(StoriedLatchTest, AGameWithoutALatchStaysUnknown)
{
    startGame();
    put(players[0], "Test Rock", ZoneNames::TABLE);
    // A restored older state carries no latch: the game does not claim false.
    gamestate::GameScalars scalars = gamestate::captureGameScalars(game);
    scalars.enduringStoryTracked = false;
    gamestate::restoreGameScalars(game, scalars);
    EXPECT_EQ(game->hasEnduringStory(0), std::nullopt);
    GameEventStorage ges;
    EXPECT_EQ(castAt(players[0], "Test Story", players[0], ges), Response::RespContextError);
    EXPECT_NE(refusalOf(ges), QString()) << "an unproven condition is left to the player";
    EXPECT_EQ(lifeOf(players[0]), 40);
}

TEST_F(StoriedLatchTest, ASkippedCheckMakesAMissingLatchUnknownButKeepsASetOne)
{
    startGame(false);
    put(players[0], "Test Rock", ZoneNames::TABLE);
    put(players[0], "Test Rock", ZoneNames::TABLE);
    put(players[0], "Test King", ZoneNames::TABLE);
    GameEventStorage ges;
    game->applyAdvisorySbas(ges); // automation is off: the check is skipped, nothing was learned
    EXPECT_EQ(game->hasEnduringStory(0), std::nullopt) << "not \"no\": the server did not look";
    EXPECT_EQ(game->hasEnduringStory(1), std::nullopt);
    gamestate::GameScalars scalars = gamestate::captureGameScalars(game);
    scalars.enduringStory.insert(2); // a latch seen earlier stays true
    gamestate::restoreGameScalars(game, scalars);
    EXPECT_EQ(game->hasEnduringStory(2), std::optional<bool>(true));
}

TEST_F(StoriedLatchTest, UndoPutsTheLatchBack)
{
    startGame();
    put(players[0], "Test Rock", ZoneNames::TABLE);
    put(players[0], "Test Rock", ZoneNames::TABLE);
    Server_Card *king = put(players[0], "Test King", ZoneNames::HAND);
    ASSERT_NE(king, nullptr);
    ASSERT_EQ(playFromHand(players[0], king), Response::RespOk);
    ASSERT_EQ(game->hasEnduringStory(0), std::optional<bool>(true));
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    EXPECT_EQ(game->hasEnduringStory(0), std::optional<bool>(false));
}

TEST_F(StoriedLatchTest, APhasedOutPermanentDoesNotCount)
{
    startGame();
    put(players[0], "Test Rock", ZoneNames::TABLE);
    put(players[0], "Test Rock", ZoneNames::TABLE);
    Server_Card *king = put(players[0], "Test King", ZoneNames::TABLE);
    ASSERT_NE(king, nullptr);
    king->setPhasedOut(true);
    GameEventStorage ges;
    game->applyAdvisorySbas(ges);
    EXPECT_EQ(game->hasEnduringStory(0), std::optional<bool>(false));
    king->setPhasedOut(false);
    game->applyAdvisorySbas(ges);
    EXPECT_EQ(game->hasEnduringStory(0), std::optional<bool>(true));
}

TEST_F(StoriedLatchTest, AnUnreadPermanentLeavesAMissingLatchUnknown)
{
    startGame();
    put(players[0], "Test Rock", ZoneNames::TABLE);
    ASSERT_NE(put(players[0], kUnscripted, ZoneNames::TABLE), nullptr);
    GameEventStorage ges;
    game->applyAdvisorySbas(ges);
    EXPECT_EQ(game->hasEnduringStory(0), std::nullopt);
    put(players[0], "Test Rock", ZoneNames::TABLE);
    put(players[0], "Test King", ZoneNames::TABLE);
    game->applyAdvisorySbas(ges);
    EXPECT_EQ(game->hasEnduringStory(0), std::optional<bool>(true));
}

TEST_F(StoriedLatchTest, ALifeGateBesideTheStoryIsReadAfterTheEarlierGain)
{
    startGame();
    put(players[0], "Test Rock", ZoneNames::TABLE);
    put(players[0], "Test Rock", ZoneNames::TABLE);
    put(players[0], "Test King", ZoneNames::TABLE);
    GameEventStorage ges;
    game->applyAdvisorySbas(ges);
    ASSERT_EQ(game->hasEnduringStory(0), std::optional<bool>(true));
    Server_Card *spell = put(players[0], "Test Surge", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(lifeOf(players[0]), 46) << "a latched story does not settle the life total the first step changes";
}

TEST_F(StoriedLatchTest, AContinuousStaticReadsTheLatch)
{
    startGame();
    Server_Card *bard = put(players[0], "Test Bard", ZoneNames::TABLE);
    Server_Card *rocks[2] = {put(players[0], "Test Rock", ZoneNames::TABLE),
                             put(players[0], "Test Rock", ZoneNames::TABLE)};
    Server_Card *king = put(players[0], "Test King", ZoneNames::HAND);
    ASSERT_NE(bard, nullptr);
    ASSERT_NE(king, nullptr);
    recompute();
    EXPECT_EQ(bard->getPT(), QStringLiteral("1/1")) << "never latched";

    ASSERT_EQ(playFromHand(players[0], king), Response::RespOk);
    EXPECT_EQ(bard->getPT(), QStringLiteral("3/3"));
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    EXPECT_EQ(bard->getPT(), QStringLiteral("1/1")) << "the undo takes the latch and the bonus back";

    ASSERT_EQ(playFromHand(players[0], king), Response::RespOk);
    leave(players[0], rocks[0]);
    leave(players[0], rocks[1]);
    recompute();
    EXPECT_EQ(bard->getPT(), QStringLiteral("3/3")) << "latched: the board no longer proves it";
    // A card that arrives now has no bonus to keep: only the latch can give it one.
    Server_Card *later = put(players[0], "Test Bard", ZoneNames::TABLE);
    ASSERT_NE(later, nullptr);
    recompute();
    EXPECT_EQ(later->getPT(), QStringLiteral("3/3")) << "latched";
}

TEST_F(StoriedLatchTest, ThePanharmoniconGateReadsTheLatch)
{
    startGame();
    put(players[0], "Test Doubler", ZoneNames::TABLE);
    EXPECT_EQ(charmOffers(players[0]), 1) << "never latched: not doubled";
    Server_Card *rocks[3] = {put(players[0], "Test Rock", ZoneNames::TABLE),
                             put(players[0], "Test Rock", ZoneNames::TABLE),
                             put(players[0], "Test Rock", ZoneNames::TABLE)};
    GameEventStorage ges;
    game->applyAdvisorySbas(ges);
    for (Server_Card *rock : rocks) {
        leave(players[0], rock);
    }
    recompute();
    EXPECT_EQ(charmOffers(players[0]), 2) << "latched: doubled with nothing left to prove it";
}

TEST_F(StoriedLatchTest, LoremasterTriggerDealsDamageAfterTheBoardShrank)
{
    resolveLoremaster(2, true);
}

TEST_F(StoriedLatchTest, LoremasterTriggerWithoutAStoryOnlyDiscardsAndDraws)
{
    resolveLoremaster(1, false);
}

} // namespace
