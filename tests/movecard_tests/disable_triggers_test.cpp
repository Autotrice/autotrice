/** @file disable_triggers_test.cpp
 *  @brief Mode$ DisableTriggers: Torpor Orb, Hushbringer and the like drop the offers of the triggers they cover.
 *         Has its own scripts and deck; scripts are made-up cards in Forge syntax.
 *  @ingroup Tests
 */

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

#include <QFile>
#include <QList>
#include <QProcessEnvironment>
#include <QString>
#include <gtest/gtest.h>
#include <iostream>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_inc_counter.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_set_phase_stops.pb.h>
#include <libcockatrice/protocol/pb/command_undo_draw.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (shared by the movecard tests).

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
    void sendProtocolItem(const GameEventContainer &container) override
    {
        for (const GameEvent &event : container.event_list()) {
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                notices.append(event.GetExtension(Event_GameLogNotice::ext).notice_type());
            }
        }
    }
    QList<int> notices;
    void sendProtocolItem(const RoomEvent &) override
    {
    }
};

/// A server with a card script library, as Servatrice has when game/forge_cardsfolder is set.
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
    {"torpor", "Name:Test Torpor\nManaCost:2\nTypes:Artifact\n"
               "S:Mode$ DisableTriggers | ValidCause$ Creature | ValidMode$ ChangesZone,ChangesZoneAll | "
               "Destination$ Battlefield | Description$ Creatures entering don't cause abilities to trigger.\n"},
    {"hush",
     "Name:Test Hush\nManaCost:1 W\nTypes:Creature Faerie\nPT:1/2\n"
     "S:Mode$ DisableTriggers | ValidCause$ Creature | ValidMode$ ChangesZone,ChangesZoneAll | "
     "Destination$ Battlefield | Description$ Creatures entering or dying don't cause abilities to trigger.\n"
     "S:Mode$ DisableTriggers | ValidCause$ Creature | ValidMode$ ChangesZone,ChangesZoneAll | "
     "Origin$ Battlefield | Destination$ Graveyard | Secondary$ True | Description$ Creatures entering or dying "
     "don't cause abilities to trigger.\n"},
    {"opp_torpor", "Name:Test Opp Torpor\nManaCost:2\nTypes:Artifact\n"
                   "S:Mode$ DisableTriggers | ValidCause$ Creature.OppCtrl | ValidMode$ ChangesZone,ChangesZoneAll | "
                   "Destination$ Battlefield | Description$ Opposing creatures entering cause nothing.\n"},
    {"elesh", "Name:Test Elesh\nManaCost:4 W\nTypes:Creature Praetor\nPT:4/7\n"
              "S:Mode$ Panharmonicon | ValidMode$ ChangesZone,ChangesZoneAll | ValidCard$ Permanent.YouCtrl | "
              "ValidCause$ Permanent | Destination$ Battlefield | Description$ doubles\n"
              "S:Mode$ DisableTriggers | ValidCause$ Permanent | ValidMode$ ChangesZone,ChangesZoneAll | "
              "Destination$ Battlefield | ValidCard$ Permanent.OppCtrl+inZoneBattlefield | Description$ no opposing\n"},
    {"panha", "Name:Test Panha\nManaCost:4\nTypes:Artifact\n"
              "S:Mode$ Panharmonicon | ValidMode$ ChangesZone,ChangesZoneAll | ValidCard$ Permanent.YouCtrl | "
              "ValidCause$ Artifact,Creature | Destination$ Battlefield | Description$ doubles ETB\n"},
    {"etb_creature", "Name:Test Etb Creature\nManaCost:2\nTypes:Artifact\n"
                     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature | "
                     "TriggerZones$ Battlefield | Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"etb_land", "Name:Test Etb Land\nManaCost:2\nTypes:Artifact\n"
                 "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Land.YouCtrl | "
                 "TriggerZones$ Battlefield | Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"etb_self", "Name:Test Etb Self\nManaCost:2\nTypes:Creature Elf\nPT:1/1\n"
                 "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
                 "Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"dies_creature", "Name:Test Dies Creature\nManaCost:2\nTypes:Artifact\n"
                      "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Creature | "
                      "TriggerZones$ Battlefield | Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"exile_creature", "Name:Test Exile Creature\nManaCost:2\nTypes:Artifact\n"
                       "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Exile | ValidCard$ Creature | "
                       "TriggerZones$ Battlefield | Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"zall_creature", "Name:Test Zall Creature\nManaCost:2\nTypes:Artifact\n"
                      "T:Mode$ ChangesZoneAll | ValidCards$ Creature | Destination$ Battlefield | "
                      "TriggerZones$ Battlefield | Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"zall_permanent", "Name:Test Zall Permanent\nManaCost:2\nTypes:Artifact\n"
                       "T:Mode$ ChangesZoneAll | ValidCards$ Permanent | Destination$ Battlefield | "
                       "TriggerZones$ Battlefield | Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"hand_to_bf", "Name:Test Hand To Bf\nManaCost:2\nTypes:Artifact\n"
                   "T:Mode$ ChangesZone | Origin$ Hand | Destination$ Battlefield | ValidCard$ Creature | "
                   "TriggerZones$ Battlefield | Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"ward_line", "Name:Test Ward Line\nManaCost:2\nTypes:Artifact\n"
                  "S:Mode$ DisableTriggers | Secondary$ True | ValidTrigger$ Triggered.Ward | "
                  "ValidCard$ Creature.OppCtrl+inZoneBattlefield | Description$ ward\n"},
    {"odd_mode", "Name:Test Odd Mode\nManaCost:2\nTypes:Artifact\n"
                 "S:Mode$ DisableTriggers | ValidCause$ Creature | ValidMode$ Attacks | Description$ odd\n"},
    {"no_mode", "Name:Test No Mode\nManaCost:2\nTypes:Artifact\n"
                "S:Mode$ DisableTriggers | ValidCause$ Creature | Description$ odd\n"},
    {"secondary_false",
     "Name:Test Secondary False\nManaCost:2\nTypes:Artifact\n"
     "S:Mode$ DisableTriggers | ValidCause$ Creature | ValidMode$ ChangesZone | Destination$ Battlefield | "
     "Secondary$ False | Description$ odd\n"},
    {"odd_key", "Name:Test Odd Key\nManaCost:2\nTypes:Artifact\n"
                "S:Mode$ DisableTriggers | ValidCause$ Creature | ValidMode$ ChangesZone | Destination$ Battlefield | "
                "Condition$ Foo | Description$ odd\n"},
    {"odd_cause",
     "Name:Test Odd Cause\nManaCost:2\nTypes:Artifact\n"
     "S:Mode$ DisableTriggers | ValidCause$ Creature.Bogus | ValidMode$ ChangesZone | Destination$ Battlefield | "
     "Description$ odd\n"},
    {"leaves_form", "Name:Test Leaves Form\nManaCost:2\nTypes:Artifact\n"
                    "S:Mode$ DisableTriggers | ValidCause$ Creature | ValidMode$ ChangesZone | Origin$ Battlefield | "
                    "Description$ leaves\n"},
};

/// Real Forge scripts (FORGE_CARDSFOLDER), by file; the support test skips when it is unset.
const char *kRealCards[][2] = {{"t/torpor_orb.txt", "Torpor Orb"},
                               {"h/hushbringer.txt", "Hushbringer"},
                               {"h/hushwing_gryff.txt", "Hushwing Gryff"},
                               {"e/elesh_norn_mother_of_machines.txt", "Elesh Norn, Mother of Machines"},
                               {"d/doorkeeper_thrull.txt", "Doorkeeper Thrull"},
                               {"k/karn_argent_defender.txt", "Karn, Argent Defender"},
                               {"t/tocatli_honor_guard.txt", "Tocatli Honor Guard"}};

QString realScript(const QString &file)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/" + file);
    return !folder.isEmpty() && f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Torpor", "Test Torpor", "Test Hush", "Test Opp Torpor", "Test Elesh", "Test Panha", "Test Etb Creature",
          "Test Etb Land", "Test Etb Self", "Test Etb Self", "Test Dies Creature", "Test Exile Creature",
          "Test Zall Creature", "Test Zall Permanent", "Test Hand To Bf", "Test Bear", "Test Bear", "Test Bear"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class DisableTriggersTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};
    ResponseContainer rc{0};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        for (const auto &[file, name] : kRealCards) {
            if (const QString text = realScript(file); !text.isEmpty()) {
                server.library.addScript(file, text);
            }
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
        ASSERT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from the library to @p to (a zone name) outside any command.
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

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    /// A client's Command_MoveCard of @p cards in one command, from @p from to the same player's @p to.
    Response::ResponseCode
    moveCmd(Server_Player *player, const QList<Server_Card *> &cards, const char *from, const char *to)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(from);
        for (const Server_Card *card : cards) {
            cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        }
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(to);
        cmd->set_x(0);
        cmd->set_y(0);
        return send(player, command);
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

    /// Enters @p name from @p player's hand and returns the offers it caused (on every player's stack).
    int enterAndCount(Server_Player *player, const QString &name)
    {
        Server_Card *card = place(player, name, ZoneNames::HAND);
        const int before = total();
        EXPECT_EQ(moveCmd(player, {card}, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
        return total() - before;
    }

    int total() const
    {
        // G1a: identical offers from one event share a token; count the triggers each token stands for.
        int members = 0;
        for (Server_Player *player : {players[0], players[1], players[2]}) {
            for (const Server_Card *offer : offers(player)) {
                members += offer->getOfferCount();
            }
        }
        return members;
    }

    /// True when the face has a DisableTriggers static and no static of it is vetoed.
    bool staticAccepted(const QString &name)
    {
        const auto lookup = server.library.find(name);
        if (!lookup || lookup.face < 0) {
            return false;
        }
        const rules::CardFace &face = lookup.script->faces[lookup.face];
        bool has = false;
        for (const rules::ScriptAbility &ability : face.statics) {
            has = has || ability.api == QLatin1String("DisableTriggers");
        }
        return has && !rules::checkSupport(face).vetoedByStatic;
    }
};

TEST_F(DisableTriggersTest, TorporOrbDropsACreaturesOwnEnterTrigger)
{
    startGame();
    EXPECT_EQ(enterAndCount(players[0], "Test Etb Self"), 1) << "no disabler: the creature's own trigger is offered";
    place(players[0], "Test Torpor", ZoneNames::TABLE);
    EXPECT_EQ(enterAndCount(players[0], "Test Etb Self"), 0);
}

TEST_F(DisableTriggersTest, OtherPermanentsWatchersAreDroppedButNonCreatureCausesStillTrigger)
{
    startGame();
    place(players[0], "Test Etb Creature", ZoneNames::TABLE);
    place(players[1], "Test Etb Creature", ZoneNames::TABLE);
    place(players[0], "Test Etb Land", ZoneNames::TABLE);
    EXPECT_EQ(enterAndCount(players[0], "Test Bear"), 2) << "no disabler: both creature watchers trigger";
    EXPECT_EQ(enterAndCount(players[0], "Forest"), 1) << "no disabler: the land watcher triggers";
    place(players[0], "Test Torpor", ZoneNames::TABLE);
    EXPECT_EQ(enterAndCount(players[0], "Test Bear"), 0) << "a creature entering causes no trigger, whoever owns it";
    EXPECT_EQ(enterAndCount(players[1], "Test Bear"), 0);
    EXPECT_EQ(enterAndCount(players[0], "Forest"), 1) << "a land entering is not covered";
}

TEST_F(DisableTriggersTest, TheDisablersOwnEnteringIsSubjectToIt)
{
    startGame();
    place(players[0], "Test Etb Creature", ZoneNames::TABLE);
    EXPECT_EQ(enterAndCount(players[0], "Test Hush"), 0) << "Hushbringer is a creature entering with its own static on";
}

TEST_F(DisableTriggersTest, HushbringerDropsADiesTriggerAndAnEnterTriggerButNotAnExileLeave)
{
    startGame();
    place(players[0], "Test Hush", ZoneNames::TABLE);
    place(players[0], "Test Dies Creature", ZoneNames::TABLE);
    place(players[0], "Test Exile Creature", ZoneNames::TABLE);
    place(players[0], "Test Etb Creature", ZoneNames::TABLE);
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *bear2 = place(players[0], "Test Bear", ZoneNames::TABLE);
    const int before = total();
    ASSERT_EQ(moveCmd(players[0], {bear}, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
    EXPECT_EQ(total(), before) << "a creature dying causes no trigger";
    ASSERT_EQ(moveCmd(players[0], {bear2}, ZoneNames::TABLE, ZoneNames::EXILE), Response::RespOk);
    EXPECT_EQ(total(), before + 1) << "exile is not dying: the leaves-to-exile trigger still fires";
    EXPECT_EQ(enterAndCount(players[0], "Test Bear"), 0) << "and a creature entering is covered by the first static";
}

TEST_F(DisableTriggersTest, AnOpponentOnlyCauseDropsTheOpponentsEnteringOnly)
{
    startGame();
    place(players[0], "Test Opp Torpor", ZoneNames::TABLE);
    place(players[0], "Test Etb Creature", ZoneNames::TABLE);
    EXPECT_EQ(enterAndCount(players[0], "Test Bear"), 1) << "the controller's own creature still triggers";
    EXPECT_EQ(enterAndCount(players[1], "Test Bear"), 0) << "an opponent's creature entering does not";
}

TEST_F(DisableTriggersTest, EleshNornDropsOpposingWatchersWhileDoublingItsControllersOwn)
{
    startGame();
    place(players[0], "Test Elesh", ZoneNames::TABLE);
    place(players[0], "Test Etb Creature", ZoneNames::TABLE);
    place(players[1], "Test Etb Creature", ZoneNames::TABLE);
    EXPECT_EQ(enterAndCount(players[0], "Test Bear"), 2) << "mine triggers twice, the opponent's not at all";
    EXPECT_EQ(enterAndCount(players[1], "Test Bear"), 2) << "whoever enters, only the opponent's watcher is silenced";
}

TEST_F(DisableTriggersTest, DisablingBeatsPanharmoniconStyleDoubling)
{
    startGame();
    place(players[0], "Test Panha", ZoneNames::TABLE);
    place(players[0], "Test Etb Creature", ZoneNames::TABLE);
    EXPECT_EQ(enterAndCount(players[0], "Test Bear"), 2) << "doubled without the disabler";
    place(players[0], "Test Torpor", ZoneNames::TABLE);
    EXPECT_EQ(enterAndCount(players[0], "Test Bear"), 0) << "no copy of a disabled trigger";
}

TEST_F(DisableTriggersTest, TheStaticStopsWhenItsSourceLeavesPlay)
{
    startGame();
    Server_Card *torpor = place(players[0], "Test Torpor", ZoneNames::TABLE);
    place(players[0], "Test Etb Creature", ZoneNames::TABLE);
    EXPECT_EQ(enterAndCount(players[0], "Test Bear"), 0);
    ASSERT_EQ(moveCmd(players[0], {torpor}, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
    EXPECT_EQ(enterAndCount(players[0], "Test Bear"), 1) << "triggers are back once the source is gone";
}

TEST_F(DisableTriggersTest, TwoDisablersDropATriggerOnceAndLeaveOthersAlone)
{
    startGame();
    place(players[0], "Test Torpor", ZoneNames::TABLE);
    place(players[0], "Test Torpor", ZoneNames::TABLE);
    place(players[0], "Test Etb Creature", ZoneNames::TABLE);
    place(players[0], "Test Etb Land", ZoneNames::TABLE);
    EXPECT_EQ(enterAndCount(players[0], "Test Bear"), 0);
    EXPECT_EQ(enterAndCount(players[0], "Forest"), 1) << "an uncovered trigger is neither dropped nor offered twice";
}

TEST_F(DisableTriggersTest, AChangesZoneAllBatchLosesOnlyTheCardsTheStaticCovers)
{
    startGame();
    place(players[0], "Test Torpor", ZoneNames::TABLE);
    place(players[0], "Test Zall Creature", ZoneNames::TABLE);
    place(players[0], "Test Zall Permanent", ZoneNames::TABLE);
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::HAND);
    Server_Card *forest = place(players[0], "Forest", ZoneNames::HAND);
    int before = total();
    ASSERT_EQ(moveCmd(players[0], {bear}, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    EXPECT_EQ(total(), before) << "a batch of one creature: both batch watchers are dropped";
    Server_Card *bear2 = place(players[0], "Test Bear", ZoneNames::HAND);
    before = total();
    ASSERT_EQ(moveCmd(players[0], {bear2, forest}, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    EXPECT_EQ(total(), before + 1) << "creature and land together: only the watcher of permanents, for the land";
}

TEST_F(DisableTriggersTest, AnOriginAndDestinationZoneChangeTriggerIsDroppedToo)
{
    startGame();
    place(players[0], "Test Hand To Bf", ZoneNames::TABLE);
    EXPECT_EQ(enterAndCount(players[0], "Test Bear"), 1);
    place(players[0], "Test Torpor", ZoneNames::TABLE);
    EXPECT_EQ(enterAndCount(players[0], "Test Bear"), 0);
}

TEST_F(DisableTriggersTest, NothingIsDroppedWithAutomationOff)
{
    startGame(false);
    place(players[0], "Test Torpor", ZoneNames::TABLE);
    place(players[0], "Test Etb Creature", ZoneNames::TABLE);
    EXPECT_EQ(enterAndCount(players[0], "Test Bear"), 0) << "automation off offers nothing at all";
}

TEST_F(DisableTriggersTest, UnknownKeysAndValuesStayRefused)
{
    for (const char *name : {"Test Odd Mode", "Test No Mode", "Test Secondary False", "Test Odd Key", "Test Odd Cause",
                             "Test Leaves Form"}) {
        const auto lookup = server.library.find(name);
        ASSERT_TRUE(lookup) << name;
        EXPECT_TRUE(rules::checkSupport(lookup.script->faces[lookup.face]).vetoedByStatic) << name;
    }
    for (const char *name : {"Test Torpor", "Test Hush", "Test Opp Torpor", "Test Elesh", "Test Ward Line"}) {
        EXPECT_TRUE(staticAccepted(name)) << name;
    }
}

TEST_F(DisableTriggersTest, TheSevenRealCardsAreAccepted)
{
    if (realScript(kRealCards[0][0]).isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER is not set";
    }
    for (const auto &[file, name] : kRealCards) {
        EXPECT_TRUE(staticAccepted(name)) << name;
    }
}

} // namespace
