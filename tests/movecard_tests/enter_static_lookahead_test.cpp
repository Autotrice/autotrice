/** @file enter_static_lookahead_test.cpp
 *  @brief S4-5: CR 614.12 static lookahead during ETB planning.
 *         Projects existing battlefield continuous statics (Blood Moon / Urborg / Mycosynth Lattice /
 *         RemoveAllAbilities / SetColor / AddColor) and the entering permanent's own static abilities onto EnterPlan
 *         before choosing ETB replacements, ignoring simultaneous newcomers, and leaving Unknown static interactions
 *         manual with a notice + gap record (Decision #3).
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_gap_recorder.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QSet>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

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

class CaptureUserInterface : public Server_AbstractUserInterface
{
public:
    QList<Event_GameLogNotice> notices;

    CaptureUserInterface(Server *_server, const ServerInfo_User &_userInfo) : Server_AbstractUserInterface(_server)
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
    void sendProtocolItem(const GameEventContainer &gec) override
    {
        for (const auto &item : gec.event_list()) {
            if (item.HasExtension(Event_GameLogNotice::ext)) {
                notices.append(item.GetExtension(Event_GameLogNotice::ext));
            }
        }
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
    int getPromptTimeoutSeconds() const override
    {
        return 5;
    }
};

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"plains", "Name:Plains\nTypes:Basic Land Plains\n"},
    {"blood_moon", "Name:Test Blood Moon\nManaCost:2 R\nTypes:Enchantment\n"
                   "S:Mode$ Continuous | Affected$ Land.nonBasic | AddType$ Mountain | RemoveLandTypes$ True\n"},
    {"urborg", "Name:Test Urborg\nManaCost:no cost\nTypes:Legendary Land\n"
               "S:Mode$ Continuous | Affected$ Land | AddType$ Swamp\n"},
    {"all_zone_swamp", "Name:Test All Zone Swamp\nManaCost:2 B\nTypes:Enchantment\n"
                       "S:Mode$ Continuous | Affected$ Land | AddType$ Swamp | AffectedZone$ All\n"},
    {"all_types_nexus", "Name:Test All Types Nexus\nManaCost:2\nTypes:Artifact\n"
                        "S:Mode$ Continuous | Affected$ Enchantment | AddType$ Creature | AddAllCreatureTypes$ True | "
                        "AffectedZone$ All\n"},
    {"goblin_remover", "Name:Test Goblin Remover\nManaCost:2 W\nTypes:Enchantment\n"
                       "S:Mode$ Continuous | Affected$ Creature.Goblin | RemoveAllAbilities$ True\n"},
    {"lattice", "Name:Test Lattice\nManaCost:6\nTypes:Artifact\n"
                "S:Mode$ Continuous | Affected$ Card | AddType$ Artifact\n"},
    {"dress_down", "Name:Test Dress Down\nManaCost:1 U\nTypes:Enchantment\n"
                   "S:Mode$ Continuous | Affected$ Creature | RemoveAllAbilities$ True\n"},
    {"artifact_remover", "Name:Test Artifact Remover\nManaCost:2 W\nTypes:Enchantment\n"
                         "S:Mode$ Continuous | Affected$ Artifact | RemoveAllAbilities$ True\n"},
    {"walker_remover", "Name:Test Walker Remover\nManaCost:2 W\nTypes:Enchantment\n"
                       "S:Mode$ Continuous | Affected$ Planeswalker | RemoveAllAbilities$ True\n"},
    {"self_remover", "Name:Test Self Remover\nManaCost:3 U\nTypes:Creature Wizard\nPT:2/2\n"
                     "S:Mode$ Continuous | Affected$ Creature | RemoveAllAbilities$ True\n"},
    {"painter_red", "Name:Test Painter Red\nManaCost:2\nTypes:Artifact\n"
                    "S:Mode$ Continuous | Affected$ Card | AddColor$ Red\n"},
    {"shock",
     "Name:Test Shock\nManaCost:no cost\nTypes:Land Island Swamp\n"
     "R:Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplaceWith$ DBTap | ReplacementResult$ "
     "Updated | Description$ As CARDNAME enters, you may pay 2 life.\n"
     "SVar:DBTap:DB$ Tap | ETB$ True | Defined$ Self | UnlessCost$ PayLife<2> | UnlessPayer$ You\n"},
    {"vivid", "Name:Test Vivid\nManaCost:no cost\nTypes:Land\n"
              "R:Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplaceWith$ LandTapped | "
              "ReplacementResult$ Updated\n"
              "SVar:LandTapped:DB$ Tap | Defined$ Self | ETB$ True | SubAbility$ DBAddCounter\n"
              "SVar:DBAddCounter:DB$ PutCounter | ETB$ True | Defined$ Self | CounterType$ CHARGE | CounterNum$ 2\n"},
    {"dual_island", "Name:Test Dual Island\nManaCost:no cost\nTypes:Land Plains Island\n"},
    {"swamp_check",
     "Name:Test Swamp Check\nManaCost:no cost\nTypes:Land\n"
     "R:Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplaceWith$ LandTapped | "
     "ReplacementResult$ Updated\n"
     "SVar:LandTapped:DB$ Tap | Defined$ Self | ETB$ True | ConditionPresent$ Swamp.YouCtrl | ConditionCompare$ EQ0\n"},
    {"mtn_tapper", "Name:Test Mountain Tapper\nManaCost:2 R\nTypes:Enchantment\n"
                   "R:Event$ Moved | ValidCard$ Mountain.OppCtrl | Destination$ Battlefield | ReplaceWith$ ETBTapped | "
                   "ReplacementResult$ Updated | ActiveZones$ Battlefield\n"
                   "SVar:ETBTapped:DB$ Tap | ETB$ True | Defined$ ReplacedCard\n"},
    {"swamp_tapper", "Name:Test Swamp Tapper\nManaCost:2 B\nTypes:Enchantment\n"
                     "R:Event$ Moved | ValidCard$ Swamp.OppCtrl | Destination$ Battlefield | ReplaceWith$ ETBTapped | "
                     "ReplacementResult$ Updated | ActiveZones$ Battlefield\n"
                     "SVar:ETBTapped:DB$ Tap | ETB$ True | Defined$ ReplacedCard\n"},
    {"art_tapper", "Name:Test Artifact Tapper\nManaCost:2\nTypes:Artifact\n"
                   "R:Event$ Moved | ValidCard$ Artifact.OppCtrl | Destination$ Battlefield | ReplaceWith$ ETBTapped | "
                   "ReplacementResult$ Updated | ActiveZones$ Battlefield\n"
                   "SVar:ETBTapped:DB$ Tap | ETB$ True | Defined$ ReplacedCard\n"},
    {"red_tapper", "Name:Test Red Tapper\nManaCost:2 W\nTypes:Enchantment\n"
                   "R:Event$ Moved | ValidCard$ Creature.Red+OppCtrl | Destination$ Battlefield | "
                   "ReplaceWith$ ETBTapped | ReplacementResult$ Updated | ActiveZones$ Battlefield\n"
                   "SVar:ETBTapped:DB$ Tap | ETB$ True | Defined$ ReplacedCard\n"},
    {"creature_tapper",
     "Name:Test Creature Tapper\nManaCost:2 W\nTypes:Creature Knight\nPT:2/2\n"
     "R:Event$ Moved | ValidCard$ Creature.OppCtrl | Destination$ Battlefield | ReplaceWith$ ETBTapped | "
     "ReplacementResult$ Updated | ActiveZones$ Battlefield\n"
     "SVar:ETBTapped:DB$ Tap | ETB$ True | Defined$ ReplacedCard\n"},
    {"island_untapper",
     "Name:Test Island Untapper\nManaCost:2 U\nTypes:Enchantment\n"
     "R:Event$ Moved | ValidCard$ Island.YouCtrl | Destination$ Battlefield | ReplaceWith$ ETBUntapped | "
     "ReplacementResult$ Updated | ActiveZones$ Battlefield\n"
     "SVar:ETBUntapped:DB$ Untap | ETB$ True | Defined$ ReplacedCard\n"},
    {"kismet", "Name:Test Kismet\nManaCost:3 W\nTypes:Enchantment\n"
               "R:Event$ Moved | ValidCard$ Creature.OppCtrl,Land.OppCtrl | Destination$ Battlefield | "
               "ReplaceWith$ ETBTapped | ReplacementResult$ Updated | ActiveZones$ Battlefield\n"
               "SVar:ETBTapped:DB$ Tap | ETB$ True | Defined$ ReplacedCard\n"},
    {"clone", "Name:Test Clone\nManaCost:3 U\nTypes:Creature Shapeshifter\nPT:0/0\n"
              "K:ETBReplacement:Copy:DBCopy:Optional\nSVar:DBCopy:DB$ Clone | Choices$ Creature.Other\n"},
    {"art_clone", "Name:Test Artifact Clone\nManaCost:4\nTypes:Artifact\n"
                  "K:ETBReplacement:Copy:DBCopy:Optional\nSVar:DBCopy:DB$ Clone | Choices$ Permanent.Other\n"},
    {"spirit", "Name:Test Color Spirit\nManaCost:2 W\nTypes:Creature Angel\nPT:2/2\n"
               "K:ETBReplacement:Other:ChooseColor\nSVar:ChooseColor:DB$ ChooseColor | Defined$ You\n"
               "K:etbCounter:P1P1:1\n"},
    {"devourer", "Name:Test Devourer\nManaCost:3 R\nTypes:Creature Dragon\nPT:2/2\nK:Devour:2\n"},
    {"hydra", "Name:Test Hydra\nManaCost:2 G\nTypes:Creature Hydra\nPT:2/2\nK:etbCounter:P1P1:3\n"},
    {"tap_no_untap", "Name:Test Tap No Untap\nManaCost:2 B\nTypes:Creature Skeleton\nPT:2/2\n"
                     "K:etbCounter:P1P1:2\n"
                     "R:Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplaceWith$ SelfTapped | "
                     "ReplacementResult$ Updated\nSVar:SelfTapped:DB$ Tap | Defined$ Self | ETB$ True\n"
                     "R:Event$ Untap | ValidCard$ Card.Self | ValidStepTurnToController$ You | Layer$ CantHappen\n"},
    {"walker", "Name:Test Walker\nManaCost:3 W\nTypes:Legendary Planeswalker Tester\nLoyalty:3\n"},
    {"self_artifact_creature", "Name:Test Self Artifact Bear\nManaCost:2\nTypes:Creature Construct\nPT:2/2\n"
                               "S:Mode$ Continuous | AffectedDefined$ Self | AddType$ Artifact\n"},
    {"self_red_creature", "Name:Test Self Red Bear\nManaCost:2 G\nTypes:Creature Bear\nPT:2/2\n"
                          "S:Mode$ Continuous | AffectedDefined$ Self | SetColor$ Red\n"},
    {"god", "Name:Test God\nManaCost:3 B\nTypes:Legendary Enchantment Creature God\nPT:5/7\n"
            "K:etbCounter:P1P1:1\n"
            "S:Mode$ Continuous | AffectedDefined$ Self | RemoveType$ Creature | CheckSVar$ X | SVarCompare$ LT5\n"
            "SVar:X:Count$Devotion.Black\n"},
    {"shrine", "Name:Test Shrine\nManaCost:B B B B\nTypes:Enchantment\n"},
    {"crowd_remover", "Name:Test Crowd Remover\nManaCost:2 W\nTypes:Enchantment\n"
                      "S:Mode$ Continuous | Affected$ Creature | RemoveAllAbilities$ True | "
                      "IsPresent$ Creature.YouCtrl | PresentCompare$ GE3\n"},
    {"dark_hydra", "Name:Test Dark Hydra\nManaCost:B B B B\nTypes:Creature Hydra\nPT:2/2\nK:etbCounter:P1P1:3\n"},
    {"bronze_hydra", "Name:Test Bronze Hydra\nManaCost:3\nTypes:Artifact Creature Hydra\nPT:2/2\n"
                     "K:etbCounter:P1P1:3\n"},
    {"altar_hydra", "Name:Test Altar Hydra\nManaCost:2 G\nTypes:Creature Hydra\nPT:2/2\nK:etbCounter:P1P1:3\n"
                    "S:Mode$ Devotion | ValidPlayer$ You\n"},
    {"uncertain_type",
     "Name:Test Uncertain Type\nManaCost:2 U\nTypes:Enchantment\n"
     "S:Mode$ Continuous | Affected$ Creature | AddType$ Artifact | CheckSVar$ Bogus | SVarCompare$ GE1\n"
     "SVar:Bogus:Count$BogusUnsupported\n"},
    {"put_land", "Name:Test Raise One\nManaCost:1 B\nTypes:Sorcery\n"
                 "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | TargetMin$ 1 | TargetMax$ 1 | "
                 "ValidTgts$ Card\n"},
    {"raise_two", "Name:Test Raise Two\nManaCost:2 B\nTypes:Sorcery\n"
                  "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | TargetMin$ 1 | TargetMax$ 2 | "
                  "ValidTgts$ Card\n"},
    {"ench_to_creature", "Name:Test Ench To Creature\nManaCost:2 G\nTypes:Enchantment\n"
                         "S:Mode$ Continuous | Affected$ Enchantment | AddType$ Creature\n"},
    {"creature_to_artifact", "Name:Test Creature To Artifact\nManaCost:2 U\nTypes:Enchantment\n"
                             "S:Mode$ Continuous | Affected$ Creature | AddType$ Artifact\n"},
    {"ench_to_land", "Name:Test Ench To Land\nManaCost:3\nTypes:Artifact\n"
                     "S:Mode$ Continuous | Affected$ Enchantment | AddType$ Land\n"},
    {"test_enchantment", "Name:Test Enchantment\nManaCost:1 W\nTypes:Enchantment\n"},
    {"chosen_color_bear", "Name:Test Chosen Color Bear\nManaCost:2 W\nTypes:Creature Bear\nPT:2/2\n"
                          "K:ETBReplacement:Other:ChooseColor\nSVar:ChooseColor:DB$ ChooseColor | Defined$ You\n"
                          "S:Mode$ Continuous | AffectedDefined$ Self | SetColor$ ChosenColor\n"},
    {"chosen_type_bear",
     "Name:Test Chosen Type Bear\nManaCost:2 G\nTypes:Creature Bear\nPT:2/2\n"
     "K:ETBReplacement:Other:ChooseCT\nSVar:ChooseCT:DB$ ChooseType | Type$ Creature | ValidTypes$ Elf,Goblin\n"
     "S:Mode$ Continuous | AffectedDefined$ Self | AddType$ ChosenType\n"},
    {"elf_tapper", "Name:Test Elf Tapper\nManaCost:1 B\nTypes:Enchantment\n"
                   "R:Event$ Moved | ValidCard$ Elf.OppCtrl | Destination$ Battlefield | ReplaceWith$ ETBTapped | "
                   "ReplacementResult$ Updated | ActiveZones$ Battlefield\n"
                   "SVar:ETBTapped:DB$ Tap | ETB$ True | Defined$ ReplacedCard\n"},
    {"flying_check_land",
     "Name:Test Flying Check Land\nManaCost:no cost\nTypes:Land\n"
     "R:Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplaceWith$ LandTapped | "
     "ReplacementResult$ Updated\n"
     "SVar:LandTapped:DB$ Tap | Defined$ Self | ETB$ True | ConditionPresent$ Creature.withFlying+YouCtrl | "
     "ConditionCompare$ EQ0\n"},
    {"grant_flying_counter", "Name:Test Grant Flying Counter\nManaCost:U\nTypes:Sorcery\n"
                             "A:SP$ PutCounter | ValidTgts$ Creature | CounterType$ Flying | CounterNum$ 1\n"},
    {"creature_untapper",
     "Name:Test Creature Untapper\nManaCost:2 G\nTypes:Enchantment\n"
     "R:Event$ Moved | ValidCard$ Creature.YouCtrl | Destination$ Battlefield | ReplaceWith$ ETBUntapped | "
     "ReplacementResult$ Updated | ActiveZones$ Battlefield\n"
     "SVar:ETBUntapped:DB$ Untap | ETB$ True | Defined$ ReplacedCard\n"},
    {"all_zone_maskwood", "Name:Test All Zone Maskwood\nManaCost:4\nTypes:Artifact\n"
                          "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AffectedZone$ All | "
                          "AddAllCreatureTypes$ True\n"},
    {"all_zone_conspiracy", "Name:Test All Zone Conspiracy\nManaCost:3 B B\nTypes:Enchantment\n"
                            "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AffectedZone$ All | "
                            "AddType$ ChosenType | RemoveCreatureTypes$ True\n"},
    {"all_zone_paint", "Name:Test All Zone Paint\nManaCost:2\nTypes:Artifact\n"
                       "S:Mode$ Continuous | Affected$ Card | AddColor$ Red | AffectedZone$ All\n"},
    {"two_zone_swamp", "Name:Test Two Zone Swamp\nManaCost:2 B\nTypes:Enchantment\n"
                       "S:Mode$ Continuous | Affected$ Land | AddType$ Swamp | AffectedZone$ Battlefield,Graveyard\n"},
    {"own_creature_artifact", "Name:Test Own Creature Artifact\nManaCost:2 U\nTypes:Enchantment\n"
                              "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddType$ Artifact\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const auto &[path, text] : kScripts) {
        Q_UNUSED(path);
        const QString name = QString(text).section('\n', 0, 0).mid(5);
        deck.addCard(name, "main");
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Test Raise One", "main");
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class EnterStaticLookaheadTest : public ::testing::Test
{
protected:
    QuietRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    CaptureUserInterface *uis[3] = {};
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
            uis[i] = new CaptureUserInterface(&server, users[i]);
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

    Response::ResponseCode send(const GameCommand &command, int playerIndex = 0)
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode code = players[playerIndex]->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return code;
    }

    void drag(Server_Card *card, const char *toZone)
    {
        const int player = card->getZone()->getPlayer()->getPlayerId();
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player);
        cmd->set_start_zone(card->getZone()->getName().toStdString());
        cmd->set_target_player_id(player);
        cmd->set_target_zone(toZone);
        cmd->set_x(0);
        cmd->set_y(0);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        ASSERT_EQ(send(command, player), Response::RespOk);
    }

    Server_Card *aim(const char *spellName, const QList<Server_Card *> &targets, int playerIndex = 0)
    {
        Server_Card *spell = put(players[playerIndex], spellName, ZoneNames::STACK);
        for (const Server_Card *target : targets) {
            Command_CreateArrow arrow;
            arrow.set_start_player_id(players[playerIndex]->getPlayerId());
            arrow.set_start_zone(ZoneNames::STACK);
            arrow.set_start_card_id(spell->getId());
            arrow.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
            arrow.set_target_zone(target->getZone()->getName().toStdString());
            arrow.set_target_card_id(target->getId());
            ResponseContainer rc(0);
            GameEventStorage ges;
            EXPECT_EQ(players[playerIndex]->cmdCreateArrow(arrow, rc, ges), Response::RespOk);
        }
        return spell;
    }

    void resolve(const Server_Card *card, int playerIndex = 0)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card ? card->getId() : 12345);
        ASSERT_EQ(send(command, playerIndex), Response::RespOk);
    }

    Response::ResponseCode resolveRaw(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    void answer(const QStringList &labels)
    {
        const PendingResolve *pending = game->getPendingResolve();
        ASSERT_NE(pending, nullptr);
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_PromptResponse::ext);
        cmd->set_prompt_id(pending->promptId);
        QSet<int> used;
        for (const QString &label : labels) {
            bool found = false;
            for (int i = 0; i < pending->spec.options.size() && !found; ++i) {
                if (pending->spec.options[i].label == label && !used.contains(i)) {
                    cmd->add_option(i);
                    used.insert(i);
                    found = true;
                }
            }
            EXPECT_TRUE(found) << label.toStdString();
        }
        ASSERT_EQ(send(command, pending->responderId), Response::RespOk);
    }

    void undo(int playerIndex = 0)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        ASSERT_EQ(send(command, playerIndex), Response::RespOk);
    }

    static int counter(const Server_Card *card, const QString &type)
    {
        return card->getCounter(card->counterIdForType(type));
    }

    QList<Event_GameLogNotice> noticesOf(int playerIndex, Event_GameLogNotice::NoticeType type) const
    {
        QList<Event_GameLogNotice> out;
        for (const auto &n : uis[playerIndex]->notices) {
            if (n.notice_type() == type) {
                out.append(n);
            }
        }
        return out;
    }

    int gapCountFor(const QString &cardName) const
    {
        int total = 0;
        for (const gaplog::GapRecord &gap : game->gapRecorder().snapshot().gaps) {
            if (gap.card == cardName) {
                total += gap.count;
            }
        }
        return total;
    }
};

// 1. Blood Moon strips intrinsic ETB replacements (Shockland, Vivid) and transforms subtypes for external tap/untap.
TEST_F(EnterStaticLookaheadTest, BloodMoonStripsNonbasicEtbReplacementsAndTransformsSubtypes)
{
    startGame();
    put(players[1], "Test Blood Moon");

    // Pre-move Shockland via ChangeZone: Blood Moon removes its pay-2-life replacement -> enters untapped, 40 life.
    Server_Card *shock = put(players[0], "Test Shock", ZoneNames::GRAVE);
    Server_Card *putShock = aim("Test Raise One", {shock});
    resolve(putShock);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().contains(shock));
    EXPECT_FALSE(shock->getTapped());
    EXPECT_EQ(players[0]->getLifeTotal(), 40);

    undo();
    EXPECT_TRUE(zone(players[0], ZoneNames::GRAVE)->getCards().contains(shock));
    EXPECT_EQ(players[0]->getLifeTotal(), 40);

    // Pre-move Vivid land: Blood Moon removes SelfEntersTapped + Charge counters -> enters untapped with 0 counters.
    Server_Card *vivid = put(players[0], "Test Vivid", ZoneNames::GRAVE);
    Server_Card *putVivid = aim("Test Raise One", {vivid});
    resolve(putVivid);
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().contains(vivid));
    EXPECT_FALSE(vivid->getTapped());
    EXPECT_EQ(counter(vivid, QStringLiteral("CHARGE")), 0);

    // Manual move of Shockland under Blood Moon also skips prompt and enters untapped.
    Server_Card *shock2 = put(players[0], "Test Shock", ZoneNames::HAND);
    drag(shock2, ZoneNames::TABLE);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_FALSE(shock2->getTapped());
    EXPECT_EQ(players[0]->getLifeTotal(), 40);

    // Mountain Tapper vs Island Untapper: Blood Moon turns Dual Island into Mountain (not Island), so Mountain Tapper
    // taps it.
    put(players[1], "Test Mountain Tapper");
    put(players[0], "Test Island Untapper");
    Server_Card *dual = put(players[0], "Test Dual Island", ZoneNames::GRAVE);
    Server_Card *putDual = aim("Test Raise One", {dual});
    resolve(putDual);
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().contains(dual));
    EXPECT_TRUE(dual->getTapped());
}

// 2. Urborg projects Swamp onto entering lands (including itself) and existing lands for Checklands.
TEST_F(EnterStaticLookaheadTest, UrborgAppliesSwampToEnteringLandsAndItself)
{
    startGame();
    // Plains on table + Urborg -> Swamp Checkland sees Plains as Swamp and enters untapped.
    put(players[1], "Test Urborg");
    put(players[0], "Plains");
    Server_Card *check = put(players[0], "Test Swamp Check", ZoneNames::GRAVE);
    Server_Card *putCheck = aim("Test Raise One", {check});
    resolve(putCheck);
    EXPECT_FALSE(check->getTapped());

    // Plain Forest entering while Urborg + Swamp Tapper are out becomes a Swamp as it enters -> Swamp Tapper taps it.
    put(players[1], "Test Swamp Tapper");
    Server_Card *forest = put(players[0], "Forest", ZoneNames::GRAVE);
    Server_Card *putForest = aim("Test Raise One", {forest});
    resolve(putForest);
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().contains(forest));
    EXPECT_TRUE(forest->getTapped());

    // Urborg itself entering applies its own AddType$ Swamp static (CR 614.12) -> Swamp Tapper taps Urborg.
    Server_Card *urborg0 = put(players[0], "Test Urborg", ZoneNames::GRAVE);
    Server_Card *putUrborg = aim("Test Raise One", {urborg0});
    resolve(putUrborg);
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().contains(urborg0));
    EXPECT_TRUE(urborg0->getTapped());
}

// An AffectedZone$ All grant goes through the one timestamp-ordered Layer 4 pass and honours Affected$: it makes an
// entering Forest a Swamp but leaves an entering creature alone, and applying it is not an uncertainty.
TEST_F(EnterStaticLookaheadTest, AllZoneTypeGrantRespectsAffectedSelector)
{
    startGame();
    put(players[1], "Test All Zone Swamp");
    put(players[1], "Test Swamp Tapper");
    Server_Card *forest = put(players[0], "Forest", ZoneNames::GRAVE);
    resolve(aim("Test Raise One", {forest}));
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().contains(forest));
    EXPECT_TRUE(forest->getTapped());

    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::GRAVE);
    resolve(aim("Test Raise One", {bear}));
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().contains(bear));
    EXPECT_FALSE(bear->getTapped());
}

// An existing permanent made a changeling by an AffectedZone$ All grant (AddAllCreatureTypes$) is a Goblin, so a
// Goblin-only ability remover strips its ETB tapper.
TEST_F(EnterStaticLookaheadTest, AllZoneAllCreatureTypesMakesExistingHolderAChangeling)
{
    startGame();
    put(players[1], "Test All Types Nexus");
    put(players[1], "Test Goblin Remover");
    put(players[1], "Test Kismet");
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::STACK);
    resolve(bear);
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().contains(bear));
    EXPECT_FALSE(bear->getTapped());
}

// 3. Mycosynth Lattice projects Artifact onto entering permanents for external tappers and Artifact RemoveAllAbilities.
TEST_F(EnterStaticLookaheadTest, MycosynthLatticeProjectsArtifactBeforeEtbReplacements)
{
    startGame();
    put(players[1], "Test Lattice");
    put(players[1], "Test Artifact Tapper");

    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::STACK);
    resolve(bear);
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().contains(bear));
    EXPECT_TRUE(bear->getTapped());

    undo();
    EXPECT_TRUE(zone(players[0], ZoneNames::STACK)->getCards().contains(bear));
    EXPECT_FALSE(bear->getTapped());

    // Lattice + Artifact Remover strips Hydra's etbCounter as it enters.
    put(players[1], "Test Artifact Remover");
    Server_Card *hydra = put(players[0], "Test Hydra", ZoneNames::STACK);
    resolve(hydra);
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().contains(hydra));
    EXPECT_EQ(counter(hydra, QStringLiteral("P1P1")), 0);
}

// 4. RemoveAllAbilities (Dress Down) suppresses Clone, ChooseColor, Devour, SelfEntersTapped, SelfDoesntUntap,
//    etbCounter, while external replacements, Planeswalker loyalty, and Artifact Clone -> Creature CR 616.1f work.
TEST_F(EnterStaticLookaheadTest, RemoveAllAbilitiesSuppressesSelfEtbReplacementsAndReevaluatesOnCopy)
{
    startGame();
    put(players[1], "Test Dress Down");
    put(players[0], "Test Bear"); // valid copy/devour target if abilities weren't lost

    // Clone does not prompt to copy.
    Server_Card *clone = put(players[0], "Test Clone", ZoneNames::STACK);
    resolve(clone);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(clone->getCopyOf().isEmpty());
    undo();
    EXPECT_TRUE(zone(players[0], ZoneNames::STACK)->getCards().contains(clone));

    // Color Spirit does not prompt for color and enters with 0 counters.
    Server_Card *spirit = put(players[0], "Test Color Spirit", ZoneNames::STACK);
    resolve(spirit);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(spirit->getChosenColor().isEmpty());
    EXPECT_EQ(counter(spirit, QStringLiteral("P1P1")), 0);

    // Devourer does not prompt to devour and Bear remains on table.
    Server_Card *devourer = put(players[0], "Test Devourer", ZoneNames::STACK);
    resolve(devourer);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(counter(devourer, QStringLiteral("P1P1")), 0);

    // Tap + NoUntap + etbCounter creature enters untapped, can untap, 0 counters.
    Server_Card *skel = put(players[0], "Test Tap No Untap", ZoneNames::STACK);
    resolve(skel);
    EXPECT_FALSE(skel->getTapped());
    EXPECT_FALSE(skel->getDoesntUntap());
    EXPECT_EQ(counter(skel, QStringLiteral("P1P1")), 0);

    // External Kismet still taps an entering creature under Dress Down.
    put(players[1], "Test Kismet");
    Server_Card *bear2 = put(players[0], "Test Bear", ZoneNames::STACK);
    resolve(bear2);
    EXPECT_TRUE(bear2->getTapped());

    // Planeswalker loyalty is intrinsic (CR 306.5b), still enters with 3 loyalty under Walker Remover.
    put(players[1], "Test Walker Remover");
    Server_Card *walker = put(players[0], "Test Walker", ZoneNames::STACK);
    resolve(walker);
    EXPECT_EQ(counter(walker, QStringLiteral("loyalty")), 3);

    // CR 616.1c -> 616.1f: Artifact Clone is NOT a Creature initially, so it prompts to copy; copying Color Spirit
    // makes it a Creature, so Dress Down strips Color Spirit's ChooseColor + etbCounter!
    Server_Card *spiritForCopy = put(players[1], "Test Color Spirit");
    ASSERT_NE(spiritForCopy, nullptr);
    Server_Card *artClone = put(players[0], "Test Artifact Clone", ZoneNames::STACK);
    resolve(artClone);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answer({"Test Color Spirit"});
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(artClone->getCopyOf(), QStringLiteral("Test Color Spirit"));
    EXPECT_TRUE(artClone->getChosenColor().isEmpty());
    EXPECT_EQ(counter(artClone, QStringLiteral("P1P1")), 0);

    // Manual drag of Color Spirit under Dress Down also skips ChooseColor and counters.
    Server_Card *manualSpirit = put(players[0], "Test Color Spirit", ZoneNames::HAND);
    drag(manualSpirit, ZoneNames::TABLE);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(manualSpirit->getChosenColor().isEmpty());
    EXPECT_EQ(counter(manualSpirit, QStringLiteral("P1P1")), 0);
}

// 5. Entering permanent's OWN static abilities apply before choosing ETB replacements (CR 614.12).
TEST_F(EnterStaticLookaheadTest, EnteringPermanentsOwnStaticsApplyBeforeEtbReplacements)
{
    startGame();
    put(players[1], "Test Artifact Tapper");
    put(players[1], "Test Red Tapper");
    put(players[1], "Test Dress Down");

    // Self-artifact creature -> Artifact Tapper taps it.
    Server_Card *selfArt = put(players[0], "Test Self Artifact Bear", ZoneNames::STACK);
    resolve(selfArt);
    EXPECT_TRUE(selfArt->getTapped());

    // Self-red creature -> Red Tapper taps it (and Dress Down doesn't block Layer 5).
    Server_Card *selfRed = put(players[0], "Test Self Red Bear", ZoneNames::STACK);
    resolve(selfRed);
    EXPECT_TRUE(selfRed->getTapped());

    // Theros God with Devotion 1 (< 5): enters as non-Creature -> Dress Down does NOT strip its etbCounter!
    Server_Card *godLow = put(players[0], "Test God", ZoneNames::STACK);
    resolve(godLow);
    EXPECT_EQ(counter(godLow, QStringLiteral("P1P1")), 1);

    // Add Test Shrine (4 black pips + God's 1 = 5 >= 5): God enters as Creature -> Dress Down strips etbCounter!
    put(players[0], "Test Shrine");
    Server_Card *godHigh = put(players[0], "Test God", ZoneNames::STACK);
    resolve(godHigh);
    EXPECT_EQ(counter(godHigh, QStringLiteral("P1P1")), 0);
}

// 6. Simultaneous newcomers in the same entering batch are ignored for CR 614.12 lookahead.
TEST_F(EnterStaticLookaheadTest, SimultaneousNewcomersAreIgnoredDuringLookahead)
{
    startGame();
    // Pre-move batch: Dress Down + Color Spirit enter together via Raise Two -> Dress Down does NOT suppress Spirit.
    Server_Card *dress = put(players[1], "Test Dress Down", ZoneNames::GRAVE);
    Server_Card *spirit = put(players[1], "Test Color Spirit", ZoneNames::GRAVE);
    Server_Card *raise = aim("Test Raise Two", {dress, spirit});
    resolve(raise);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answer({"Blue"});
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(spirit->getChosenColor(), QStringLiteral("Blue"));
    EXPECT_EQ(counter(spirit, QStringLiteral("P1P1")), 1);

    // Pre-move batch: Blood Moon + Shock enter together -> Blood Moon does NOT suppress Shock's Pay 2 life prompt.
    Server_Card *moon = put(players[1], "Test Blood Moon", ZoneNames::GRAVE);
    Server_Card *shock = put(players[1], "Test Shock", ZoneNames::GRAVE);
    Server_Card *raise2 = aim("Test Raise Two", {moon, shock});
    resolve(raise2);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::UnlessPay);
    answer({"Pay 2 life"});
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_FALSE(shock->getTapped());
    EXPECT_EQ(players[1]->getLifeTotal(), 38);
}

// 7. Decision #3: Unknown static interaction applies entry and leaves only uncertain ETB replacement manual with
//    RESOLVE_REFUSED notice + gaplog::recordGap, while unaffected permanents enter with no false gaps.
TEST_F(EnterStaticLookaheadTest, UnknownStaticInteractionLeavesUncertainEtbManualWithNoticeAndGap)
{
    startGame();
    put(players[1], "Test Self Remover"); // Creature with RemoveAllAbilities -> AbilityLossKind::Unknown

    // Plain Bear has no self-ETB replacement: enters cleanly with no notice or gap.
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::STACK);
    resolve(bear);
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().contains(bear));
    EXPECT_EQ(gapCountFor(QStringLiteral("Test Bear")), 0);
    EXPECT_TRUE(noticesOf(0, Event_GameLogNotice::RESOLVE_REFUSED).isEmpty());

    // Color Spirit has uncertain ChooseColor + etbCounter: enters table, no prompt, 0 counters, notice + gap recorded.
    Server_Card *spirit = put(players[0], "Test Color Spirit", ZoneNames::STACK);
    resolve(spirit);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().contains(spirit));
    EXPECT_TRUE(spirit->getChosenColor().isEmpty());
    EXPECT_EQ(counter(spirit, QStringLiteral("P1P1")), 0);
    EXPECT_FALSE(spirit->getEtbReplacementApplied());
    EXPECT_FALSE(noticesOf(0, Event_GameLogNotice::RESOLVE_REFUSED).isEmpty());
    EXPECT_GE(gapCountFor(QStringLiteral("Test Color Spirit")), 1);

    // Creature Tapper under Self Remover -> opponent's Bear tap/untap is uncertain -> enters untapped with notice +
    // gap.
    put(players[1], "Test Creature Tapper");
    Server_Card *bear2 = put(players[0], "Test Bear", ZoneNames::STACK);
    const int noticesBefore = noticesOf(0, Event_GameLogNotice::RESOLVE_REFUSED).size();
    resolve(bear2);
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().contains(bear2));
    EXPECT_FALSE(bear2->getTapped());
    EXPECT_GT(noticesOf(0, Event_GameLogNotice::RESOLVE_REFUSED).size(), noticesBefore);
    EXPECT_GE(gapCountFor(QStringLiteral("Test Bear")), 1);

    // Uncertain type-changer + Artifact Tapper on fresh board -> Bear tap/untap is uncertain -> enters untapped + gap.
    delete game;
    game = nullptr;
    for (auto *ui : uis) {
        ui->notices.clear();
    }
    startGame();
    put(players[1], "Test Uncertain Type");
    put(players[1], "Test Artifact Tapper");
    Server_Card *bear3 = put(players[0], "Test Bear", ZoneNames::STACK);
    resolve(bear3);
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().contains(bear3));
    EXPECT_FALSE(bear3->getTapped());
    EXPECT_FALSE(noticesOf(0, Event_GameLogNotice::RESOLVE_REFUSED).isEmpty());
    EXPECT_GE(gapCountFor(QStringLiteral("Test Bear")), 1);
}

// 8. Automation off refuses resolve and leaves manual moves untouched.
TEST_F(EnterStaticLookaheadTest, AutomationOffRefusesResolveAndLeavesManualUntouched)
{
    startGame(false, false);
    put(players[1], "Test Lattice");
    put(players[1], "Test Artifact Tapper");
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::STACK);
    GameEventStorage ges;
    EXPECT_EQ(resolveRaw(players[0], bear, ges), Response::RespFunctionNotAllowed);

    Server_Card *handBear = put(players[0], "Test Bear", ZoneNames::HAND);
    drag(handBear, ZoneNames::TABLE);
    EXPECT_FALSE(handBear->getTapped());
}

// 9. Layer 4 typeSources sort by timestamp across players (Blood Moon vs Urborg) and flag skipped dependencies.
TEST_F(EnterStaticLookaheadTest, Layer4TimestampOrderAndDependentGrantUncertainty)
{
    // Player 0 Urborg (earlier) then Player 1 Blood Moon (later) -> Blood Moon overwrites Swamp -> Dual enters
    // untapped.
    startGame();
    put(players[0], "Test Urborg");
    put(players[1], "Test Blood Moon");
    put(players[1], "Test Swamp Tapper");
    Server_Card *dual1 = put(players[0], "Test Dual Island", ZoneNames::GRAVE);
    resolve(aim("Test Raise One", {dual1}));
    EXPECT_FALSE(dual1->getTapped());

    // Reverse timestamps: Player 1 Blood Moon (earlier) then Player 0 Urborg (later) -> Swamp remains -> Swamp Tapper
    // taps Dual Island regardless of player index order.
    delete game;
    game = nullptr;
    for (auto *ui : uis) {
        ui->notices.clear();
    }
    startGame();
    put(players[1], "Test Blood Moon");
    put(players[0], "Test Urborg");
    put(players[1], "Test Swamp Tapper");
    Server_Card *dual2 = put(players[0], "Test Dual Island", ZoneNames::GRAVE);
    resolve(aim("Test Raise One", {dual2}));
    EXPECT_TRUE(dual2->getTapped());

    // Chained grants in timestamp order: Enchantment -> Creature (earlier) then Creature -> Artifact (later).
    delete game;
    game = nullptr;
    for (auto *ui : uis) {
        ui->notices.clear();
    }
    startGame();
    put(players[1], "Test Ench To Creature");
    put(players[0], "Test Creature To Artifact");
    put(players[1], "Test Artifact Tapper");
    Server_Card *ench1 = put(players[0], "Test Enchantment", ZoneNames::STACK);
    resolve(ench1);
    EXPECT_TRUE(ench1->getTapped());
    EXPECT_TRUE(noticesOf(0, Event_GameLogNotice::RESOLVE_REFUSED).isEmpty());
    EXPECT_EQ(gapCountFor(QStringLiteral("Test Enchantment")), 0);

    // Out-of-order chained grants: Creature -> Artifact (earlier) skipped before Enchantment -> Creature (later) ->
    // typesUncertain -> Artifact Tapper stays manual with notice + gap.
    delete game;
    game = nullptr;
    for (auto *ui : uis) {
        ui->notices.clear();
    }
    startGame();
    put(players[0], "Test Creature To Artifact");
    put(players[1], "Test Ench To Creature");
    put(players[1], "Test Artifact Tapper");
    Server_Card *ench2 = put(players[0], "Test Enchantment", ZoneNames::STACK);
    resolve(ench2);
    EXPECT_FALSE(ench2->getTapped());
    EXPECT_FALSE(noticesOf(0, Event_GameLogNotice::RESOLVE_REFUSED).isEmpty());
    EXPECT_GE(gapCountFor(QStringLiteral("Test Enchantment")), 1);
}

// 10. Post-move path (empty plan->chosenValues) falls back to sourceCard's stored chosen color and chosen type.
TEST_F(EnterStaticLookaheadTest, PostMoveChosenFallbackAppliesColorAndTypeStatics)
{
    startGame();
    put(players[1], "Test Red Tapper");
    put(players[1], "Test Elf Tapper");

    Server_Card *colorBear = put(players[0], "Test Chosen Color Bear", ZoneNames::HAND);
    drag(colorBear, ZoneNames::TABLE);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answer({"Red"});
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(colorBear->getChosenColor(), QStringLiteral("Red"));
    EXPECT_TRUE(colorBear->getTapped());

    Server_Card *typeBear = put(players[0], "Test Chosen Type Bear", ZoneNames::HAND);
    drag(typeBear, ZoneNames::TABLE);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answer({"Elf"});
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(typeBear->getChosenType(), QStringLiteral("Elf"));
    EXPECT_TRUE(typeBear->getTapped());
}

// 11. Capitalized keyword counter on table is recognized by cardMayHaveCounterKeywords, and extUntapped does not
//     suppress extTappedUnknown under CR 616.1.
TEST_F(EnterStaticLookaheadTest, KeywordCounterAndExtUntappedWithUnknownExtTap)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    resolve(aim("Test Grant Flying Counter", {bear}));
    EXPECT_EQ(counter(bear, QStringLiteral("flying")), 1);

    Server_Card *checkLand = put(players[0], "Test Flying Check Land", ZoneNames::GRAVE);
    resolve(aim("Test Raise One", {checkLand}));
    EXPECT_FALSE(checkLand->getTapped());

    // extUntapped + extTappedUnknown must not silently skip the manual fallback notice + gap.
    put(players[0], "Test Creature Untapper");
    put(players[1], "Test Self Remover");
    put(players[1], "Test Creature Tapper");
    Server_Card *enteringBear = put(players[0], "Test Bear", ZoneNames::STACK);
    resolve(enteringBear);
    EXPECT_FALSE(enteringBear->getTapped());
    EXPECT_FALSE(noticesOf(0, Event_GameLogNotice::RESOLVE_REFUSED).isEmpty());
    EXPECT_GE(gapCountFor(QStringLiteral("Test Bear")), 1);
}

// 12. existingTypesOf keeps first skipped-dep step count across later skips and tracks skipped RemoveLandTypes$ True.
TEST_F(EnterStaticLookaheadTest, ExistingTypesOfPreservesFirstSkipAndTracksRemoveLandDep)
{
    // Earlier skip (Creature -> Artifact) + middle grant (Ench -> Creature) + later skip (Land -> Swamp) must keep
    // typesUncertain=true on existing holder Test Kismet so Test Artifact Remover flags AbilityLossKind::Unknown.
    startGame();
    put(players[1], "Test Creature To Artifact");
    put(players[1], "Test Ench To Creature");
    put(players[1], "Test Urborg");
    put(players[1], "Test Artifact Remover");
    put(players[1], "Test Kismet");
    Server_Card *bear1 = put(players[0], "Test Bear", ZoneNames::STACK);
    resolve(bear1);
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().contains(bear1));
    EXPECT_FALSE(bear1->getTapped());
    EXPECT_FALSE(noticesOf(0, Event_GameLogNotice::RESOLVE_REFUSED).isEmpty());
    EXPECT_GE(gapCountFor(QStringLiteral("Test Bear")), 1);

    // Skipped RemoveLandTypes$ True (Blood Moon) before a later static turns existing holder Test Kismet into a Land
    // must set intrinsicUncertain=true on existingCardLoss so the ETB tapper stays manual.
    delete game;
    game = nullptr;
    for (auto *ui : uis) {
        ui->notices.clear();
    }
    startGame();
    put(players[1], "Test Blood Moon");
    put(players[1], "Test Ench To Land");
    put(players[1], "Test Kismet");
    Server_Card *bear2 = put(players[0], "Test Bear", ZoneNames::STACK);
    resolve(bear2);
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().contains(bear2));
    EXPECT_FALSE(bear2->getTapped());
    EXPECT_FALSE(noticesOf(0, Event_GameLogNotice::RESOLVE_REFUSED).isEmpty());
    EXPECT_GE(gapCountFor(QStringLiteral("Test Bear")), 1);
}

// A type line that was skipped and still doesn't match the final types leaves nothing uncertain, whether it was asked
// about the entering creature or about a permanent already in play.
TEST_F(EnterStaticLookaheadTest, ASkippedTypeLineThatStillDoesNotMatchStaysAutomatic)
{
    startGame();
    put(players[1], "Test Blood Moon");
    put(players[1], "Test Goblin Remover");
    put(players[1], "Test Kismet");
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::STACK);
    resolve(bear);
    EXPECT_TRUE(bear->getTapped());
    EXPECT_TRUE(noticesOf(0, Event_GameLogNotice::RESOLVE_REFUSED).isEmpty());

    // Urborg's line is skipped and a later line then applies to the entering creature.
    put(players[1], "Test Urborg");
    put(players[0], "Test Creature To Artifact");
    Server_Card *second = put(players[0], "Test Bear", ZoneNames::STACK);
    resolve(second);
    EXPECT_TRUE(second->getTapped());
    EXPECT_TRUE(noticesOf(0, Event_GameLogNotice::RESOLVE_REFUSED).isEmpty());
}

// A skipped line is matched again from its own source: a YouCtrl line that a later one lets apply to its controller's
// permanent already in play leaves that permanent's types uncertain.
TEST_F(EnterStaticLookaheadTest, ASkippedOwnControlLineIsMatchedFromItsSource)
{
    startGame();
    put(players[1], "Test Own Creature Artifact");
    put(players[1], "Test Ench To Creature");
    put(players[1], "Test Artifact Remover");
    put(players[1], "Test Kismet");
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::STACK);
    resolve(bear);
    EXPECT_FALSE(bear->getTapped());
    EXPECT_FALSE(noticesOf(0, Event_GameLogNotice::RESOLVE_REFUSED).isEmpty());
}

// An entering creature takes its types from an AffectedZone$ All line: a Goblin, so a Goblin-only remover strips its
// enters-with counters.
TEST_F(EnterStaticLookaheadTest, AllZoneLinesGiveAnEnteringCreatureItsTypes)
{
    for (const char *changer : {"Test All Zone Maskwood", "Test All Zone Conspiracy"}) {
        SCOPED_TRACE(changer);
        delete game;
        game = nullptr;
        startGame();
        put(players[0], changer)->setChosenType(QStringLiteral("Goblin"));
        put(players[1], "Test Goblin Remover");
        Server_Card *hydra = put(players[0], "Test Hydra", ZoneNames::STACK);
        resolve(hydra);
        EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().contains(hydra));
        EXPECT_EQ(counter(hydra, QStringLiteral("P1P1")), 0);
    }
}

// Colour lines for every zone, and type lines for a list of zones, are read too.
TEST_F(EnterStaticLookaheadTest, ColourAndZoneListLinesAreRead)
{
    startGame();
    put(players[1], "Test All Zone Paint");
    put(players[1], "Test Red Tapper");
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::STACK);
    resolve(bear);
    EXPECT_TRUE(bear->getTapped());

    put(players[1], "Test Two Zone Swamp");
    put(players[1], "Test Swamp Tapper");
    Server_Card *forest = put(players[0], "Forest", ZoneNames::GRAVE);
    resolve(aim("Test Raise One", {forest}));
    EXPECT_TRUE(forest->getTapped());
}

// #3958: a God already in play doesn't leave the types on the board in doubt while something enters, as long as its
// devotion says the same with the entering permanent counted. The remover asks for three creatures you control.
TEST_F(EnterStaticLookaheadTest, AGodThatStaysNoCreatureLeavesTheEnteringCardAutomatic)
{
    startGame();
    put(players[0], "Test God"); // devotion 1: not a creature
    put(players[0], "Test Bear");
    put(players[0], "Test Crowd Remover");
    Server_Card *hydra = put(players[0], "Test Hydra", ZoneNames::STACK);
    resolve(hydra); // two creatures: it keeps its ability
    EXPECT_EQ(counter(hydra, QStringLiteral("P1P1")), 3);
    EXPECT_EQ(gapCountFor(QStringLiteral("Test Hydra")), 0);
}

TEST_F(EnterStaticLookaheadTest, AGodThatStaysACreatureIsCountedWhileSomethingEnters)
{
    startGame();
    put(players[0], "Test God");
    put(players[0], "Test Shrine"); // devotion 5: a creature
    put(players[0], "Test Bear");
    put(players[0], "Test Crowd Remover");
    Server_Card *hydra = put(players[0], "Test Hydra", ZoneNames::STACK);
    resolve(hydra); // three creatures: it has no ability as it enters
    EXPECT_EQ(counter(hydra, QStringLiteral("P1P1")), 0);
    EXPECT_EQ(gapCountFor(QStringLiteral("Test Hydra")), 0);
}

TEST_F(EnterStaticLookaheadTest, AnEnteringCardThatMakesTheGodACreatureLeavesItInDoubt)
{
    startGame();
    put(players[0], "Test God"); // devotion 1: not a creature
    put(players[0], "Test Bear");
    put(players[0], "Test Crowd Remover");
    Server_Card *hydra = put(players[0], "Test Dark Hydra", ZoneNames::STACK);
    resolve(hydra); // devotion 5 with it on the battlefield
    EXPECT_EQ(counter(hydra, QStringLiteral("P1P1")), 0);
    EXPECT_GE(gapCountFor(QStringLiteral("Test Dark Hydra")), 1); // left to the players
}

TEST_F(EnterStaticLookaheadTest, AnEnteringCardWithNoColouredSymbolLeavesTheGodAsItIs)
{
    startGame();
    put(players[0], "Test God"); // devotion 1: not a creature
    put(players[0], "Test Bear");
    put(players[0], "Test Crowd Remover");
    Server_Card *first = put(players[0], "Test Bronze Hydra", ZoneNames::STACK);
    resolve(first); // two creatures: it keeps its ability
    EXPECT_EQ(counter(first, QStringLiteral("P1P1")), 3);
    put(players[0], "Test Shrine"); // devotion 5: a creature
    Server_Card *second = put(players[0], "Test Bronze Hydra", ZoneNames::STACK);
    resolve(second); // four creatures with the God
    EXPECT_EQ(counter(second, QStringLiteral("P1P1")), 0);
    EXPECT_EQ(gapCountFor(QStringLiteral("Test Bronze Hydra")), 0);
}

TEST_F(EnterStaticLookaheadTest, ACardEnteringForAnotherPlayerDoesNotRaiseTheDevotion)
{
    startGame();
    put(players[0], "Test God"); // devotion 1: not a creature, so its controller has two creatures and not three
    put(players[0], "Test Bear");
    put(players[0], "Test Bear");
    put(players[0], "Test Crowd Remover");
    Server_Card *hydra = put(players[1], "Test Dark Hydra", ZoneNames::STACK);
    resolve(hydra, 1); // four black symbols, but not for the God's controller
    EXPECT_EQ(counter(hydra, QStringLiteral("P1P1")), 3);
    EXPECT_EQ(gapCountFor(QStringLiteral("Test Dark Hydra")), 0);
}

TEST_F(EnterStaticLookaheadTest, AnEnteringCardThatRaisesDevotionLeavesTheGodInDoubt)
{
    startGame();
    put(players[0], "Test God"); // devotion 1: not a creature
    put(players[0], "Test Bear");
    put(players[0], "Test Crowd Remover");
    Server_Card *hydra = put(players[0], "Test Altar Hydra", ZoneNames::STACK);
    resolve(hydra); // it raises devotion itself
    EXPECT_EQ(counter(hydra, QStringLiteral("P1P1")), 0);
    EXPECT_GE(gapCountFor(QStringLiteral("Test Altar Hydra")), 1); // left to the players
}

} // namespace
