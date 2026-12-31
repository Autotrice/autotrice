/** @file etb_copy_test.cpp
 *  @brief Tests for enters-as-a-copy (ETB-COPY): Clone prompt, copied P/T, decline/empty-board 0/0 SBA,
 *         mandatory pick, unreadable variants, undo, and automation-off. Scripts are made-up cards in Forge syntax.
 *  @ingroup Tests
 */

#include "game/copy_origin.h"
#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/game_state_snapshot.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_effect_statics.h"
#include "game/server_enter_event.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
#include "game/server_sba.h"
#include "movecard_test_fixture.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_game_say.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/copy_spec.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>
#include <memory>

// RNG_Abstract *rng = nullptr; is defined by movecard_rng.cpp, which this target links.

namespace
{

using movecard_test::LowestRng;

using movecard_test::QuietUserInterface;

/// A server with a card script library, as Servatrice has when game/forge_cardsfolder is set.
using movecard_test::ScriptedServer;

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"clone",
     "Name:Test Clone\nManaCost:3 U\nTypes:Creature Shapeshifter\nPT:0/0\n"
     "K:ETBReplacement:Copy:DBCopy:Optional\n"
     "SVar:DBCopy:DB$ Clone | Choices$ Creature.Other | SpellDescription$ You may have CARDNAME enter as a copy.\n"},
    {"mandatory", "Name:Test Mandatory\nManaCost:3\nTypes:Creature Shapeshifter\nPT:0/0\n"
                  "K:ETBReplacement:Copy:DBCopy\nSVar:DBCopy:DB$ Clone | Choices$ Creature.Other\n"},
    {"fancy", "Name:Test Fancy\nManaCost:3\nTypes:Creature Shapeshifter\nPT:0/0\n"
              "K:ETBReplacement:Copy:DBCopy:Optional\n"
              "SVar:DBCopy:DB$ Clone | Choices$ Creature.Other | GainThisAbility$ True\n"},
    {"mods", "Name:Test Mods\nManaCost:3\nTypes:Creature Shapeshifter\nPT:0/0\n"
             "K:ETBReplacement:Copy:DBCopy:Optional\n"
             "SVar:DBCopy:DB$ Clone | Choices$ Creature.Other | AddTypes$ Illusion & Artifact | AddKeywords$ Haste | "
             "SetPower$ 7 | SetToughness$ 7\n"},
    {"modstype", "Name:Test Typed\nManaCost:3\nTypes:Creature Shapeshifter\nPT:0/0\n"
                 "K:ETBReplacement:Copy:DBCopy:Optional\n"
                 "SVar:DBCopy:DB$ Clone | Choices$ Creature.Other | AddTypes$ Dragon | AddKeywords$ Flying\n"},
    {"tappedcopy", "Name:Test Tapped Copy\nManaCost:3 U\nTypes:Creature Shapeshifter\nPT:0/0\n"
                   "K:ETBReplacement:Copy:DBCopy:Optional\n"
                   "SVar:DBCopy:DB$ Clone | Choices$ Creature.Other | IntoPlayTapped$ True\n"},
    {"gravecopy", "Name:Test Grave Copy\nManaCost:3 B\nTypes:Creature Shapeshifter\nPT:0/0\n"
                  "K:ETBReplacement:Copy:DBCopy:Optional\n"
                  "SVar:DBCopy:DB$ Clone | Choices$ Creature.Other | ChoiceZone$ Graveyard\n"},
    {"graveown", "Name:Test Grave Own\nManaCost:3 B\nTypes:Creature Shapeshifter\nPT:0/0\n"
                 "K:ETBReplacement:Copy:DBCopy:Optional\n"
                 "SVar:DBCopy:DB$ Clone | Choices$ Creature.YouOwn | ChoiceZone$ Graveyard\n"},
    {"graveopp", "Name:Test Grave Opp\nManaCost:3 B\nTypes:Creature Shapeshifter\nPT:0/0\n"
                 "K:ETBReplacement:Copy:DBCopy:Optional\n"
                 "SVar:DBCopy:DB$ Clone | Choices$ Creature.OppOwn | ChoiceZone$ Graveyard\n"},
    {"graveperm", "Name:Test Grave Perm\nManaCost:3 B\nTypes:Creature Shapeshifter\nPT:0/0\n"
                  "K:ETBReplacement:Copy:DBCopy:Optional\n"
                  "SVar:DBCopy:DB$ Clone | Choices$ Permanent | ChoiceZone$ Graveyard\n"},
    {"instant", "Name:Test Instant\nManaCost:U\nTypes:Instant\nA:SP$ Draw | NumCards$ 1\n"},
    {"sorcery", "Name:Test Sorcery\nManaCost:1 B\nTypes:Sorcery\nA:SP$ Draw | NumCards$ 1\n"},
    {"tapwatcher", "Name:Test Tap Watcher\nManaCost:2\nTypes:Artifact\n"
                   "T:Mode$ Taps | ValidCard$ Creature | Execute$ TrigDraw\n"
                   "SVar:TrigDraw:DB$ Draw | NumCards$ 1\n"},
    {"legendbear", "Name:Test Legend Bear\nManaCost:1 G\nTypes:Legendary Creature Bear\nPT:2/2\n"},
    {"walker", "Name:Test Walker\nManaCost:3 U\nTypes:Legendary Planeswalker Test\nLoyalty:4\n"},
    {"giant", "Name:Test Giant\nManaCost:5\nTypes:Creature Giant\nPT:5/5\n"},
    {"elf", "Name:Test Elf\nManaCost:G\nTypes:Creature Elf\nPT:1/1\n"},
    {"reflection",
     "Name:Test Reflection\nTypes:Instant\n"
     "A:SP$ Effect | ValidTgts$ Creature.nonLegendary | RememberObjects$ Targeted | ReplacementEffects$ ReplaceETB | "
     "Triggers$ TrigRemove\n"
     "SVar:ReplaceETB:Event$ Moved | Destination$ Battlefield | ValidCard$ Creature,Planeswalker | ReplaceWith$ "
     "EnterAsCopy | Layer$ Copy | ReplacementResult$ Updated\n"
     "SVar:EnterAsCopy:DB$ Clone | Defined$ Remembered | CloneTarget$ ReplacedCard | SubAbility$ DBImprint\n"
     "SVar:DBImprint:DB$ Bookkeeping | ImprintCards$ ReplacedCard\n"
     "SVar:TrigRemove:Mode$ ChangesZoneAll | CheckSVar$ Z | Execute$ ExileSelf | Static$ True\n"
     "SVar:ExileSelf:DB$ ChangeZone | Origin$ Command | Destination$ Exile | Defined$ Self\n"
     "SVar:Z:Imprinted$Amount\n"},
    {"exceptionscopy",
     "Name:Test Exceptions Copy\nManaCost:3 U\nTypes:Legendary Creature Shapeshifter\nPT:0/0\n"
     "K:ETBReplacement:Copy:DBCopy:Optional\n"
     "SVar:DBCopy:DB$ Clone | Choices$ Creature.Other | SetColor$ Black | SetCreatureTypes$ Zombie | "
     "RemoveCardTypes$ True | RemoveSubTypes$ True | AddTypes$ Artifact Creature | NonLegendary$ True\n"},
    {"diregraf_ghoul",
     "Name:Diregraf Ghoul\nManaCost:B\nTypes:Creature Zombie\nPT:2/2\n"
     "R:Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplacementResult$ Updated | ReplaceWith$ "
     "ETBTapped | Description$ CARDNAME enters tapped.\n"
     "SVar:ETBTapped:DB$ Tap | Defined$ Self | ETB$ True\n"},
    {"devourer", "Name:Test Devourer\nManaCost:3 R\nTypes:Creature Dragon\nPT:1/1\nK:Devour:2\n"},
    {"chooser", "Name:Test Chooser\nManaCost:2 G\nTypes:Creature Elf\nPT:1/1\n"
                "K:ETBReplacement:Other:ChooseColor\nSVar:ChooseColor:DB$ ChooseColor | Defined$ You\n"},
    {"returnandtoken",
     "Name:Test Return and Token\nManaCost:1 W\nTypes:Sorcery\n"
     "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | ValidTgts$ Creature | TgtZone$ Graveyard | "
     "SubAbility$ DBToken\n"
     "SVar:DBToken:DB$ Token | TokenScript$ w_1_1_pilot_test | TokenOwner$ You\n"},
    {"clone_real", "Name:Clone\nManaCost:3 U\nTypes:Creature Shapeshifter\nPT:0/0\n"
                   "K:ETBReplacement:Copy:DBCopy:Optional\n"
                   "SVar:DBCopy:DB$ Clone | Choices$ Creature.Other | SpellDescription$ You may have CARDNAME enter as "
                   "a copy of any creature on the battlefield.\n"},
    {"phyrexian_metamorph",
     "Name:Phyrexian Metamorph\nManaCost:3 UP\nTypes:Artifact Creature Phyrexian Shapeshifter\nPT:0/0\n"
     "K:ETBReplacement:Copy:DBCopy:Optional\n"
     "SVar:DBCopy:DB$ Clone | Choices$ Creature.Other,Artifact.Other | AddTypes$ Artifact | SpellDescription$ You may "
     "have CARDNAME enter as a copy of any artifact or creature on the battlefield, except it's an artifact in "
     "addition "
     "to its other types.\n"},
    {"tenelves", "Name:Test Ten Elves\nManaCost:1 G\nTypes:Sorcery\n"
                 "A:SP$ Token | TokenScript$ test_elf_token | TokenAmount$ 10 | TokenOwner$ You\n"},
    {"sixtyelves", "Name:Test Sixty Elves\nManaCost:1 G\nTypes:Sorcery\n"
                   "A:SP$ Token | TokenScript$ test_elf_token | TokenAmount$ 60 | TokenOwner$ You\n"},
    {"staticwatcher", "Name:Test Static Watcher\nManaCost:2 W\nTypes:Enchantment\n"
                      "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature | "
                      "Static$ True | Execute$ GrowWatcher\n"
                      "SVar:GrowWatcher:DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear",        "Test Bear",        "Test Clone",         "Test Clone",
                             "Test Mandatory",   "Test Fancy",       "Test Mods",          "Test Typed",
                             "Test Tapped Copy", "Test Tapped Copy", "Test Grave Copy",    "Test Grave Own",
                             "Test Grave Opp",   "Test Grave Perm",  "Test Instant",       "Test Sorcery",
                             "Test Tap Watcher", "Test Legend Bear", "Test Legend Bear",   "Test Exceptions Copy",
                             "Test Giant",       "Test Elf",         "Test Reflection",    "Test Walker",
                             "Diregraf Ghoul",   "Test Devourer",    "Test Chooser",       "Test Return and Token",
                             "Test Ten Elves",   "Test Sixty Elves", "Test Static Watcher"}) {
        deck.addCard(name, "main");
    }
    for (const char *name : {"Clone", "Phyrexian Metamorph", "Test Reflection", "Test Giant"}) {
        deck.addCard(name, "main");
        deck.addCard(name, "main");
    }
    deck.addCard("Clone", "main");
    deck.addCard("Clone", "main");
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class EtbCopyTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};
    ResponseContainer rc{0};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        server.library.addTokenScript("w_1_1_pilot_test",
                                      "Name:Test Pilot Token\nManaCost:no cost\nTypes:Artifact Creature Pilot\nPT:1/1\n"
                                      "Oracle:\n");
        server.library.addTokenScript(
            "test_elf_token", "Name:Test Elf Token\nManaCost:no cost\nColors:green\nTypes:Creature Elf\nPT:1/1\n");
        for (int i = 0; i < 2; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new QuietUserInterface(&server, users[i]);
        }
        startGame();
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

    std::unique_ptr<GameEventStorage> last; ///< the events of the last send()

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        last = std::make_unique<GameEventStorage>();
        return player->processGameCommand(command, rc, *last);
    }

    /// The notices of type @p type among the events of the last send().
    QList<Event_GameLogNotice> noticesOf(Event_GameLogNotice::NoticeType type) const
    {
        QList<Event_GameLogNotice> out;
        if (!last) {
            return out;
        }
        for (const auto *item : last->getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == type) {
                out.append(event.GetExtension(Event_GameLogNotice::ext));
            }
        }
        return out;
    }

    /// A command that changes nothing on the board, so any notices in it come from the SBA pass.
    void say(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_GameSay::ext)->set_message("hi");
        ASSERT_EQ(send(player, command), Response::RespOk);
    }

    /// Like put(), but without a command, so the server does no SBA pass until the next command.
    Server_Card *putQuiet(Server_Player *player, const QString &name)
    {
        Server_CardZone *deck = zone(player, ZoneNames::DECK);
        for (int i = 0; i < deck->getCards().size(); ++i) {
            if (deck->getCards()[i]->getName() == name) {
                const QList<Server_Card *> before = zone(player, ZoneNames::TABLE)->getCards();
                CardToMove cardMove;
                cardMove.set_card_id(i);
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&cardMove}, zone(player, ZoneNames::TABLE), 0, 0),
                          Response::RespOk);
                for (Server_Card *card : zone(player, ZoneNames::TABLE)->getCards()) {
                    if (!before.contains(card)) {
                        return card;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString() << " in the library";
        return nullptr;
    }

    void setPt(Server_Player *player, Server_Card *card, const char *value)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_SetCardAttr::ext);
        cmd->set_zone(ZoneNames::TABLE);
        cmd->set_card_id(card->getId());
        cmd->set_attribute(AttrPT);
        cmd->set_attr_value(value);
        ASSERT_EQ(send(player, command), Response::RespOk);
    }

    int countNamed(Server_Player *player, const char *zoneName, const QString &name)
    {
        int count = 0;
        for (const Server_Card *card : zone(player, zoneName)->getCards()) {
            count += card->getName() == name ? 1 : 0;
        }
        return count;
    }

    /// Moves a card between zones with a client's Command_MoveCard, so the server recomputes afterwards.
    Server_Card *move(Server_Player *player, Server_Card *card, const char *toZone)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(card->getZone()->getName().toStdString());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(toZone);
        cmd->set_x(0);
        cmd->set_y(0);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        const QList<Server_Card *> before = zone(player, toZone)->getCards();
        EXPECT_EQ(send(player, command), Response::RespOk);
        for (Server_Card *moved : zone(player, toZone)->getCards()) {
            if (!before.contains(moved)) {
                return moved;
            }
        }
        return nullptr;
    }

    /// Takes the first card called @p name from hand or library to the battlefield.
    Server_Card *put(Server_Player *player, const QString &name)
    {
        Server_Card *inHand = nullptr;
        for (Server_Card *card : zone(player, ZoneNames::HAND)->getCards()) {
            if (card->getName() == name) {
                inHand = card;
                break;
            }
        }
        if (!inHand) {
            const QList<Server_Card *> deck = zone(player, ZoneNames::DECK)->getCards();
            for (int i = 0; i < deck.size() && !inHand; ++i) {
                if (deck[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, ZoneNames::HAND)->getCards();
                    CardToMove cardMove;
                    cardMove.set_card_id(i);
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, ZoneNames::DECK), {&cardMove},
                                               zone(player, ZoneNames::HAND), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, ZoneNames::HAND)->getCards()) {
                        if (!before.contains(moved)) {
                            inHand = moved;
                        }
                    }
                }
            }
        }
        if (!inHand) {
            ADD_FAILURE() << "no " << name.toStdString();
            return nullptr;
        }
        return move(player, inHand, ZoneNames::TABLE);
    }

    void attach(Server_Player *owner, Server_Card *aura, Server_Card *target)
    {
        Command_AttachCard cmd;
        cmd.set_start_zone(ZoneNames::TABLE);
        cmd.set_card_id(aura->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(ZoneNames::TABLE);
        cmd.set_target_card_id(target->getId());
        GameEventStorage ges;
        ASSERT_EQ(owner->cmdAttachCard(cmd, rc, ges), Response::RespOk);
    }

    /// Sets a named counter with a client's Command_SetCardCounter, so the server recomputes P/T afterwards.
    void counter(Server_Player *player, Server_Card *card, const char *type, int value)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_SetCardCounter::ext);
        cmd->set_zone(ZoneNames::TABLE);
        cmd->set_card_id(card->getId());
        cmd->set_counter_type(type);
        cmd->set_counter_value(value);
        ASSERT_EQ(send(player, command), Response::RespOk);
    }

    QList<SbaFinding> sbas()
    {
        return computeAdvisorySbas(game, server.library);
    }

    QList<SbaFinding> sbasOfKind(SbaFinding::Kind kind)
    {
        QList<SbaFinding> out;
        for (const SbaFinding &finding : sbas()) {
            if (finding.kind == kind) {
                out.append(finding);
            }
        }
        return out;
    }

    /// Answers the open prompt with @p options (empty: decline).
    Response::ResponseCode answer(Server_Player *player, std::initializer_list<unsigned> options)
    {
        const PendingResolve *pending = game->getPendingResolve();
        EXPECT_NE(pending, nullptr);
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_PromptResponse::ext);
        cmd->set_prompt_id(pending ? pending->promptId : 0);
        for (unsigned o : options) {
            cmd->add_option(o);
        }
        return send(player, command);
    }
};

TEST_F(EtbCopyTest, EntersAsACopyTakesTheCopiedPTAndUndoesAsOneUnit)
{
    put(players[0], "Test Bear");
    Server_Card *clone = put(players[1], "Test Clone");
    ASSERT_NE(clone, nullptr);
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr);
    EXPECT_TRUE(pending->enterCopy);
    EXPECT_EQ(pending->spec.min, 0); // "you may"
    ASSERT_EQ(pending->spec.options.size(), 1);
    EXPECT_EQ(pending->spec.options[0].label, QString("Test Bear"));
    EXPECT_EQ(countNamed(players[1], ZoneNames::TABLE, "Test Clone"), 1); // the 0/0 is not moved while asked
    ASSERT_EQ(answer(players[1], {0}), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(clone->getCopyOf(), QString("Test Bear"));
    EXPECT_EQ(clone->getPT(), QString("2/2"));
    EXPECT_EQ(countNamed(players[1], ZoneNames::TABLE, "Test Clone"), 1);
    EXPECT_TRUE(game->hasResolveHistory());
    GameCommand undo;
    undo.MutableExtension(Command_UndoResolve::ext);
    ASSERT_EQ(send(players[1], undo), Response::RespOk);
    EXPECT_TRUE(clone->getCopyOf().isEmpty());
    EXPECT_FALSE(game->hasResolveHistory()); // one record, one undo
}

TEST_F(EtbCopyTest, ChoiceZoneGraveyardCopiesACardInAGraveyardNotTheBattlefield)
{
    Server_Card *onTable = put(players[0], "Test Legend Bear");
    ASSERT_NE(onTable, nullptr);
    Server_Card *dead = put(players[0], "Test Bear");
    ASSERT_NE(dead, nullptr);
    ASSERT_NE(move(players[0], dead, ZoneNames::GRAVE), nullptr);
    Server_Card *clone = put(players[1], "Test Grave Copy");
    ASSERT_NE(clone, nullptr);
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr);
    ASSERT_EQ(pending->spec.options.size(), 1); // the graveyard card only
    EXPECT_EQ(pending->spec.options[0].label, QString("Test Bear"));
    EXPECT_EQ(pending->spec.options[0].zoneName, QString(ZoneNames::GRAVE));
    ASSERT_EQ(answer(players[1], {0}), Response::RespOk);
    EXPECT_EQ(clone->getCopyOf(), QString("Test Bear"));
    EXPECT_EQ(clone->getPT(), QString("2/2"));
    EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Test Bear"), 1); // the original stays in the graveyard

    EXPECT_TRUE(game->hasResolveHistory());
    GameCommand undo;
    undo.MutableExtension(Command_UndoResolve::ext);
    ASSERT_EQ(send(players[1], undo), Response::RespOk);
    EXPECT_TRUE(clone->getCopyOf().isEmpty());
    EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Test Bear"), 1);
    EXPECT_FALSE(game->hasResolveHistory());
}

TEST_F(EtbCopyTest, ChoiceZoneGraveyardOwnershipFiltersFaceDownPermanentAndDecline)
{
    Server_Card *ownDead = put(players[1], "Test Bear");
    ASSERT_NE(move(players[1], ownDead, ZoneNames::GRAVE), nullptr);
    Server_Card *oppDead = put(players[0], "Test Legend Bear");
    ASSERT_NE(move(players[0], oppDead, ZoneNames::GRAVE), nullptr);
    Server_Card *facedownDead = put(players[0], "Test Bear");
    ASSERT_NE(move(players[0], facedownDead, ZoneNames::GRAVE), nullptr);
    facedownDead->setFaceDown(true);
    Server_Card *deadInstant = put(players[0], "Test Instant");
    ASSERT_NE(move(players[0], deadInstant, ZoneNames::GRAVE), nullptr);
    Server_Card *deadSorcery = put(players[0], "Test Sorcery");
    ASSERT_NE(move(players[0], deadSorcery, ZoneNames::GRAVE), nullptr);

    // Permanent ignores Instant, Sorcery, and face-down cards in graveyards.
    Server_Card *permClone = put(players[1], "Test Grave Perm");
    ASSERT_NE(permClone, nullptr);
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr);
    ASSERT_EQ(pending->spec.options.size(), 2);
    for (const PromptOption &opt : pending->spec.options) {
        EXPECT_NE(opt.label, QString("Test Instant"));
        EXPECT_NE(opt.label, QString("Test Sorcery"));
    }
    ASSERT_EQ(answer(players[1], {}), Response::RespOk);

    // Remove the declined Test Grave Perm from players[1]'s graveyard so YouOwn sees only Test Bear.
    for (Server_Card *graveCard : zone(players[1], ZoneNames::GRAVE)->getCards()) {
        if (graveCard->getName() == QLatin1String("Test Grave Perm")) {
            ASSERT_NE(move(players[1], graveCard, ZoneNames::EXILE), nullptr);
            break;
        }
    }
    Server_Card *ownClone = put(players[1], "Test Grave Own");
    ASSERT_NE(ownClone, nullptr);
    pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr);
    ASSERT_EQ(pending->spec.options.size(), 1);
    EXPECT_EQ(pending->spec.options[0].label, QString("Test Bear"));
    ASSERT_EQ(answer(players[1], {}), Response::RespOk);
    EXPECT_EQ(countNamed(players[1], ZoneNames::TABLE, "Test Grave Own"), 0);
    EXPECT_EQ(countNamed(players[1], ZoneNames::GRAVE, "Test Grave Own"), 1);

    // OppOwn matches opponent's face-up creature, ignoring face-down graveyard cards.
    Server_Card *oppClone = put(players[1], "Test Grave Opp");
    ASSERT_NE(oppClone, nullptr);
    pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr);
    ASSERT_EQ(pending->spec.options.size(), 1);
    EXPECT_EQ(pending->spec.options[0].label, QString("Test Legend Bear"));
    ASSERT_EQ(answer(players[1], {}), Response::RespOk);
}

TEST_F(EtbCopyTest, DecliningLeavesThePrintedCardAndItDiesAsZeroZero)
{
    put(players[0], "Test Bear");
    put(players[1], "Test Clone");
    ASSERT_EQ(answer(players[1], {}), Response::RespOk);
    EXPECT_EQ(countNamed(players[1], ZoneNames::TABLE, "Test Clone"), 0);
    EXPECT_EQ(countNamed(players[1], ZoneNames::GRAVE, "Test Clone"), 1);
}

TEST_F(EtbCopyTest, NothingToCopyAsksNothing)
{
    put(players[1], "Test Clone");
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(countNamed(players[1], ZoneNames::GRAVE, "Test Clone"), 1); // alone, a trusted 0/0 dies
}

TEST_F(EtbCopyTest, MandatoryVariantMustPick)
{
    put(players[0], "Test Bear");
    Server_Card *card = put(players[1], "Test Mandatory");
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->spec.min, 1);
    EXPECT_NE(answer(players[1], {}), Response::RespOk);
    ASSERT_EQ(answer(players[1], {0}), Response::RespOk);
    EXPECT_EQ(card->getCopyOf(), QString("Test Bear"));
}

TEST_F(EtbCopyTest, UnreadableVariantStaysManualWithAReason)
{
    put(players[0], "Test Bear");
    put(players[1], "Test Fancy");
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    bool seen = false;
    for (const Event_GameLogNotice &n : noticesOf(Event_GameLogNotice::RESOLVE_REFUSED)) {
        seen = seen || QString::fromStdString(n.reason()).contains("etbcopy");
    }
    EXPECT_TRUE(seen);
    EXPECT_EQ(countNamed(players[1], ZoneNames::TABLE, "Test Fancy"), 1); // not moved: not trusted
}

TEST_F(EtbCopyTest, AutomationOffAutomatesNothing)
{
    delete game;
    game = nullptr;
    startGame(false);
    put(players[0], "Test Bear");
    put(players[1], "Test Clone");
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(countNamed(players[1], ZoneNames::TABLE, "Test Clone"), 1);
}

TEST_F(EtbCopyTest, CopyExceptionsAreCopiableValuesAndUndoAsOneUnit)
{
    put(players[0], "Test Bear");
    Server_Card *mods = put(players[1], "Test Mods");
    ASSERT_NE(mods, nullptr);
    ASSERT_NE(game->getPendingResolve(), nullptr); // readable now: AddTypes, AddKeywords, SetPower/Toughness
    ASSERT_EQ(answer(players[1], {0}), Response::RespOk);
    EXPECT_EQ(mods->getCopyOf(), QString("Test Bear"));
    EXPECT_EQ(mods->getPT(), QString("7/7")); // set power/toughness beat the copied 2/2
    const auto &applied = mods->getCopyMods();
    EXPECT_EQ(applied.addTypes, QStringList({"Illusion", "Artifact"}));
    EXPECT_EQ(applied.addKeywords, QStringList({"Haste"}));
    const rules::CardFacts facts = serverrules::factsOf(server.library, mods, true);
    EXPECT_TRUE(facts.types.contains("Illusion"));
    EXPECT_TRUE(facts.types.contains("Artifact"));
    EXPECT_TRUE(facts.types.contains("Bear"));
    EXPECT_TRUE(facts.keywords.contains("Haste"));
    EXPECT_TRUE(mods->getAnnotation().contains("Test Bear (also Illusion Artifact; has Haste; 7/7)"));
    ServerInfo_Card info; // what a reconnecting client is sent
    mods->getInfo(&info);
    EXPECT_EQ(QString::fromStdString(info.copy_of()), QString("Test Bear"));
    ASSERT_EQ(info.granted_keywords_size(), 1);
    EXPECT_EQ(QString::fromStdString(info.granted_keywords(0)), QString("Haste"));
    EXPECT_TRUE(QString::fromStdString(info.annotation()).contains("Illusion"));

    GameCommand undo;
    undo.MutableExtension(Command_UndoResolve::ext);
    ASSERT_EQ(send(players[1], undo), Response::RespOk);
    EXPECT_TRUE(mods->getCopyOf().isEmpty());
    EXPECT_TRUE(mods->getCopyMods().isEmpty());
    EXPECT_FALSE(mods->getAnnotation().contains("Illusion"));
    EXPECT_FALSE(game->hasResolveHistory());
}

TEST_F(EtbCopyTest, AddedTypeAndKeywordKeepTheCopiedPT)
{
    put(players[0], "Test Bear");
    Server_Card *typed = put(players[1], "Test Typed");
    ASSERT_EQ(answer(players[1], {0}), Response::RespOk);
    EXPECT_EQ(typed->getPT(), QString("2/2"));
    EXPECT_TRUE(serverrules::factsOf(server.library, typed, true).types.contains("Dragon"));
    EXPECT_FALSE(typed->getCopyMods().setsPower);
    // A copy of the copy takes the exceptions along (#4793).
    CopyOrigin origin;
    ASSERT_EQ(effecthandlers::copyOriginOf(server.library, typed, origin), QString());
    EXPECT_EQ(origin.copyOf, QString("Test Bear"));
    EXPECT_EQ(origin.mods, typed->getCopyMods());
}

TEST_F(EtbCopyTest, CopyExceptionsClearOnZoneChange)
{
    put(players[0], "Test Bear");
    Server_Card *mods = put(players[1], "Test Mods");
    ASSERT_EQ(answer(players[1], {0}), Response::RespOk);
    ASSERT_FALSE(mods->getCopyMods().isEmpty());
    Server_Card *back = move(players[1], mods, ZoneNames::HAND);
    ASSERT_NE(back, nullptr);
    EXPECT_TRUE(back->getCopyOf().isEmpty());
    EXPECT_TRUE(back->getCopyMods().isEmpty());
}

TEST_F(EtbCopyTest, DecliningAppliesNoExceptions)
{
    put(players[0], "Test Bear");
    Server_Card *mods = put(players[1], "Test Mods");
    ASSERT_EQ(answer(players[1], {}), Response::RespOk);
    EXPECT_TRUE(mods->getCopyOf().isEmpty());
    EXPECT_TRUE(mods->getCopyMods().isEmpty());
}

TEST_F(EtbCopyTest, CopyExceptionsAutomationOffAutomatesNothing)
{
    delete game;
    game = nullptr;
    startGame(false);
    put(players[0], "Test Bear");
    Server_Card *mods = put(players[1], "Test Mods");
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(mods->getCopyMods().isEmpty());
}

TEST_F(EtbCopyTest, RealCardsWithExceptionsAreReadable)
{
    const QString folder = qEnvironmentVariable("FORGE_CARDSFOLDER");
    if (folder.isEmpty()) {
        GTEST_SKIP() << "set FORGE_CARDSFOLDER to a Forge cardsfolder to read real cards";
    }
    rules::CardScriptLibrary real;
    ASSERT_GT(real.index(folder), 0);
    struct Expect
    {
        const char *name;
        QStringList types;
        QStringList keywords;
        int power; // -1: not set
    };
    // An added type (Copy Artifact), an added type and keyword (Deceptive Frostkite), keywords (Dack's Duplicate), set
    // P/T.
    for (const Expect &e :
         {Expect{"Copy Artifact", {"Enchantment"}, {}, -1}, Expect{"Deceptive Frostkite", {"Dragon"}, {"Flying"}, -1},
          Expect{"Dack's Duplicate", {}, {"Haste", "Dethrone"}, -1}, Expect{"Quicksilver Gargantuan", {}, {}, 7}}) {
        const auto lookup = real.find(e.name);
        ASSERT_TRUE(lookup) << e.name;
        const rules::EtbCopySpec spec = rules::EtbCopySpec::parse(lookup.script->faces[lookup.face]);
        EXPECT_TRUE(spec.isReadable()) << e.name << ": " << spec.unsupported.join(",").toStdString();
        EXPECT_EQ(spec.clone.addTypes, e.types) << e.name;
        EXPECT_EQ(spec.clone.addKeywords, e.keywords) << e.name;
        EXPECT_EQ(spec.clone.setsPower ? spec.clone.setPower : -1, e.power) << e.name;
    }
    // Still manual: a variant that changes the name, adds an ability or is temporary.
    for (const char *name : {"Phantasmal Image", "Cursed Mirror", "Sakashima the Impostor"}) {
        const auto lookup = real.find(name);
        if (lookup) {
            EXPECT_FALSE(rules::EtbCopySpec::parse(lookup.script->faces[lookup.face]).isReadable()) << name;
        }
    }
}

TEST_F(EtbCopyTest, IntoPlayTappedEntersTappedWithoutTapsTriggerAndUndoesTogether)
{
    put(players[0], "Test Bear");
    put(players[1], "Test Tap Watcher");
    Server_Card *copy = put(players[1], "Test Tapped Copy");
    ASSERT_NE(copy, nullptr);
    ASSERT_NE(game->getPendingResolve(), nullptr);

    ASSERT_EQ(answer(players[1], {0}), Response::RespOk);
    EXPECT_EQ(copy->getCopyOf(), QString("Test Bear"));
    EXPECT_TRUE(copy->getTapped());
    EXPECT_TRUE(noticesOf(Event_GameLogNotice::TRIGGER_OFFERED).isEmpty());
    EXPECT_TRUE(game->hasResolveHistory());

    GameCommand undo;
    undo.MutableExtension(Command_UndoResolve::ext);
    ASSERT_EQ(send(players[1], undo), Response::RespOk);
    EXPECT_FALSE(copy->getTapped());
    EXPECT_TRUE(copy->getCopyOf().isEmpty());
    EXPECT_FALSE(game->hasResolveHistory());

    Server_Card *declined = put(players[1], "Test Tapped Copy");
    ASSERT_NE(declined, nullptr);
    ASSERT_EQ(answer(players[1], {}), Response::RespOk);
    EXPECT_FALSE(declined->getTapped());
}

TEST_F(EtbCopyTest, EtbCopyExceptionsApplyColorTypesRemovalsNonLegendaryAndUndo)
{
    put(players[1], "Test Legend Bear");
    Server_Card *copy = put(players[1], "Test Exceptions Copy");
    ASSERT_NE(copy, nullptr);
    ASSERT_EQ(answer(players[1], {0}), Response::RespOk);
    EXPECT_EQ(copy->getCopyOf(), QString("Test Legend Bear"));

    const rules::CardFacts facts = serverrules::factsOf(server.library, copy, true);
    EXPECT_EQ(facts.colors, QStringList({"Black"}));
    EXPECT_TRUE(facts.types.contains("Artifact"));
    EXPECT_TRUE(facts.types.contains("Creature"));
    EXPECT_TRUE(facts.types.contains("Zombie"));
    EXPECT_FALSE(facts.types.contains("Bear"));
    EXPECT_FALSE(facts.types.contains("Shapeshifter"));
    EXPECT_FALSE(facts.types.contains("Legendary"));

    say(players[1]);
    EXPECT_TRUE(noticesOf(Event_GameLogNotice::SBA_LEGEND_RULE).isEmpty());

    GameCommand undo;
    undo.MutableExtension(Command_UndoResolve::ext);
    ASSERT_EQ(send(players[1], undo), Response::RespOk);
    EXPECT_TRUE(copy->getCopyOf().isEmpty());
    EXPECT_TRUE(copy->getCopyMods().isEmpty());
}

} // namespace

// t8-958: the rules reader for an Effect-held enter-as-a-copy line (Mystic Reflection). Scripts are Forge syntax.
namespace
{
const char *kMystic =
    "Name:Test Reflection\nTypes:Instant\n"
    "A:SP$ Effect | ValidTgts$ Creature.nonLegendary | RememberObjects$ Targeted | ReplacementEffects$ ReplaceETB | "
    "Triggers$ TrigRemove\n"
    "SVar:ReplaceETB:Event$ Moved | Destination$ Battlefield | ValidCard$ Creature,Planeswalker | ReplaceWith$ "
    "EnterAsCopy | Layer$ Copy | ReplacementResult$ Updated\n"
    "SVar:EnterAsCopy:DB$ Clone | Defined$ Remembered | CloneTarget$ ReplacedCard | SubAbility$ DBImprint\n"
    "SVar:DBImprint:DB$ Bookkeeping | ImprintCards$ ReplacedCard\n"
    "SVar:TrigRemove:Mode$ ChangesZoneAll | CheckSVar$ Z | Execute$ ExileSelf | Static$ True\n"
    "SVar:ExileSelf:DB$ ChangeZone | Origin$ Command | Destination$ Exile | Defined$ Self\n"
    "SVar:Z:Imprinted$Amount\n";

rules::ReplacementSpec readEffectLine(const QString &text, bool *retires = nullptr)
{
    const rules::CardFace face = rules::CardScript::parse(text).faces[0];
    const rules::EffectReplacementLine read =
        rules::effectReplacementLine(face.svars.value(QStringLiteral("ReplaceETB")), face.svars);
    if (retires) {
        *retires = read.retiresEffect;
    }
    return rules::ReplacementSpec::parse(face, read.line);
}

} // namespace

class EffectEnterCopyServerTest : public EtbCopyTest
{
protected:
    Server_Card *toHand(Server_Player *player, const QString &name)
    {
        Server_CardZone *deck = zone(player, ZoneNames::DECK);
        for (int i = 0; i < deck->getCards().size(); ++i) {
            if (deck->getCards()[i]->getName() == name) {
                const QList<Server_Card *> before = zone(player, ZoneNames::HAND)->getCards();
                CardToMove cardMove;
                cardMove.set_card_id(i);
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&cardMove}, zone(player, ZoneNames::HAND), 0, 0),
                          Response::RespOk);
                for (Server_Card *card : zone(player, ZoneNames::HAND)->getCards()) {
                    if (!before.contains(card)) {
                        return card;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// The named card from @p player's deck to their stack, ready to resolve.
    Server_Card *toStack(Server_Player *player, const QString &name)
    {
        Server_Card *card = toHand(player, name);
        if (!card) {
            return nullptr;
        }
        Server_CardZone *hand = zone(player, ZoneNames::HAND);
        Server_CardZone *stack = zone(player, ZoneNames::STACK);
        const QList<Server_Card *> before = stack->getCards();
        CardToMove cardMove;
        cardMove.set_card_id(card->getId());
        GameEventStorage ges;
        EXPECT_EQ(player->moveCard(ges, hand, {&cardMove}, stack, 0, 0), Response::RespOk);
        for (Server_Card *moved : stack->getCards()) {
            if (!before.contains(moved)) {
                return moved;
            }
        }
        ADD_FAILURE() << "could not put " << name.toStdString() << " on the stack";
        return nullptr;
    }

    void resolve(Server_Player *player, Server_Card *spell)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(spell ? spell->getId() : -1);
        ASSERT_EQ(send(player, command), Response::RespOk);
    }

    /// The Effect Mystic Reflection leaves: its replacement line, remembering @p chosen.
    int makeEffect(Server_Card *chosen)
    {
        Server_Card *source = toHand(players[0], "Test Reflection");
        EffectStatic effect;
        effect.controllerId = players[0]->getPlayerId();
        effect.sourcePlayerId = players[0]->getPlayerId();
        effect.sourceCardId = source->getId();
        effect.sourceCard = source;
        effect.replacements = {QStringLiteral("ReplaceETB")};
        effect.remembered.append({chosen, chosen->getId(), ZoneNames::TABLE, chosen->getZoneChanges()});
        return game->addEffectStatic(effect);
    }

    /// Takes the first card called @p name from the hand or library onto @p player's stack.
    Server_Card *putOnStack(Server_Player *player, const QString &name)
    {
        Server_CardZone *hand = zone(player, ZoneNames::HAND);
        Server_CardZone *deck = zone(player, ZoneNames::DECK);
        Server_CardZone *stack = zone(player, ZoneNames::STACK);
        for (Server_CardZone *from : {hand, deck}) {
            const QList<Server_Card *> cards = from->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() != name) {
                    continue;
                }
                Server_Card *card = cards[i];
                CardToMove cardMove;
                cardMove.set_card_id(from == deck ? i : card->getId());
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, from, {&cardMove}, stack, 0, 0), Response::RespOk);
                if (stack->getCards().contains(card)) {
                    return card;
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    Response::ResponseCode resolveSpell(Server_Player *player, const Server_Card *spell)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(spell->getId());
        return send(player, command);
    }

    Response::ResponseCode undo(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        return send(player, command);
    }

    /// Moves @p names from the hand of @p player to the battlefield in one event.
    QList<Server_Card *> enterTogether(Server_Player *player, const QStringList &names)
    {
        QList<Server_Card *> cards;
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_x(0);
        cmd->set_y(0);
        for (const QString &name : names) {
            Server_Card *card = toHand(player, name);
            cards.append(card);
            cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        }
        EXPECT_EQ(send(player, command), Response::RespOk);
        return cards;
    }
};

TEST_F(EffectEnterCopyServerTest, EveryMatchingCardOfOneEventCopiesAndTheEffectIsRetired)
{
    Server_Card *bear = put(players[0], "Test Bear");
    makeEffect(bear);
    const QList<Server_Card *> cards = enterTogether(players[1], {"Test Giant", "Test Elf", "Test Tap Watcher"});
    ASSERT_EQ(cards.size(), 3);
    EXPECT_EQ(cards[0]->getCopyOf(), QString("Test Bear"));
    EXPECT_EQ(cards[0]->getPT(), QString("2/2"));
    EXPECT_EQ(cards[1]->getCopyOf(), QString("Test Bear"));
    EXPECT_EQ(cards[1]->getPT(), QString("2/2"));
    EXPECT_TRUE(cards[2]->getCopyOf().isEmpty()) << "an artifact is not a creature or planeswalker";
    EXPECT_TRUE(game->getEffectStatics().isEmpty()) << "retired once the event is over";
    EXPECT_EQ(game->getPendingResolve(), nullptr);
}

TEST_F(EffectEnterCopyServerTest, ALaterEntryInTheSameTurnIsNotCopied)
{
    Server_Card *bear = put(players[0], "Test Bear");
    makeEffect(bear);
    const Server_Card *first = enterTogether(players[1], {"Test Giant"}).first();
    EXPECT_EQ(first->getCopyOf(), QString("Test Bear"));
    const Server_Card *later = enterTogether(players[1], {"Test Elf"}).first();
    EXPECT_TRUE(later->getCopyOf().isEmpty());
    EXPECT_EQ(later->getPT(), QString("1/1"));
}

TEST_F(EffectEnterCopyServerTest, ANonCreatureEnteringAloneLeavesTheEffectInPlace)
{
    Server_Card *bear = put(players[0], "Test Bear");
    makeEffect(bear);
    const Server_Card *watcher = enterTogether(players[1], {"Test Tap Watcher"}).first();
    EXPECT_TRUE(watcher->getCopyOf().isEmpty());
    EXPECT_EQ(game->getEffectStatics().size(), 1);
}

TEST_F(EffectEnterCopyServerTest, UndoPutsTheCreatureBackAndRestoresTheEffect)
{
    Server_Card *bear = put(players[0], "Test Bear");
    makeEffect(bear);
    game->clearResolveHistory();
    const Server_Card *giant = enterTogether(players[1], {"Test Giant"}).first();
    ASSERT_EQ(giant->getCopyOf(), QString("Test Bear"));
    ASSERT_TRUE(game->getEffectStatics().isEmpty());
    ASSERT_EQ(game->resolveRecordCount(), 1) << "one event, one entry";
    ASSERT_EQ(undo(players[1]), Response::RespOk);
    EXPECT_FALSE(game->hasUndoEntries());
    EXPECT_EQ(game->getEffectStatics().size(), 1);
    EXPECT_TRUE(giant->getCopyOf().isEmpty());
    EXPECT_EQ(giant->getZone()->getName(), QString(ZoneNames::HAND));
}

TEST_F(EffectEnterCopyServerTest, TheEffectEndsWithTheTurnUnused)
{
    Server_Card *bear = put(players[0], "Test Bear");
    makeEffect(bear);
    game->nextTurn();
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
    const Server_Card *giant = enterTogether(players[1], {"Test Giant"}).first();
    EXPECT_TRUE(giant->getCopyOf().isEmpty());
}

TEST_F(EffectEnterCopyServerTest, ACardWithItsOwnCopyLineStaysManualWithAReason)
{
    Server_Card *bear = put(players[0], "Test Bear");
    makeEffect(bear);
    const Server_Card *clone = enterTogether(players[1], {"Test Clone"}).first();
    EXPECT_TRUE(clone->getCopyOf().isEmpty());
    EXPECT_EQ(game->getEffectStatics().size(), 0) << "the refused event still used the one-shot Effect up";
}

TEST_F(EffectEnterCopyServerTest, CoverageNoLongerListsTheReplacementAsManual)
{
    const rules::CardFace face = rules::CardScript::parse(QString::fromLatin1(kMystic)).faces[0];
    const rules::EffectReplacementLine read =
        rules::effectReplacementLine(face.svars.value(QStringLiteral("ReplaceETB")), face.svars);
    EXPECT_TRUE(rules::ReplacementSpec::parse(face, read.line).isApplied());
}

TEST(EffectEnterCopyReader, ReadsTheEffectHeldCloneLine)
{
    bool retires = false;
    const rules::ReplacementSpec spec = readEffectLine(QString::fromLatin1(kMystic), &retires);
    EXPECT_EQ(spec.kind, rules::ReplacementSpec::EffectEnterCopyLine);
    EXPECT_TRUE(retires);
    EXPECT_TRUE(spec.effectEnterCopy.present);
    EXPECT_TRUE(spec.effectEnterCopy.retiresEffect);
    EXPECT_TRUE(spec.effectEnterCopy.validCard.isSupported());
    EXPECT_TRUE(spec.isApplied()); // the enter path applies it, so the card no longer counts as manual
}

TEST(EffectEnterCopyReader, ExtraBodyKeyKeepsTheOldRefusal)
{
    QString text = QString::fromLatin1(kMystic);
    text.replace(QStringLiteral("CloneTarget$ ReplacedCard |"),
                 QStringLiteral("CloneTarget$ ReplacedCard | Optional$ True |"));
    bool retires = true;
    const rules::ReplacementSpec spec = readEffectLine(text, &retires);
    EXPECT_NE(spec.kind, rules::ReplacementSpec::EffectEnterCopyLine);
    EXPECT_FALSE(retires);
    EXPECT_EQ(spec.reason(), QStringLiteral("replacement:Moved.Clone"));
}

TEST(EffectEnterCopyReader, MissingImprintTailKeepsTheOldRefusal)
{
    QString text = QString::fromLatin1(kMystic);
    text.replace(QStringLiteral(" | SubAbility$ DBImprint"), QString());
    EXPECT_NE(readEffectLine(text).kind, rules::ReplacementSpec::EffectEnterCopyLine);
}

TEST(EffectEnterCopyReader, ExtraLineKeyKeepsTheOldRefusal)
{
    QString text = QString::fromLatin1(kMystic);
    text.replace(QStringLiteral("| Layer$ Copy"), QStringLiteral("| Layer$ Copy | Optional$ True"));
    EXPECT_NE(readEffectLine(text).kind, rules::ReplacementSpec::EffectEnterCopyLine);
}

TEST(EffectEnterCopyReader, CardSelfCloneOnACardStillReadsAsEnterPrompt)
{
    const rules::CardFace face =
        rules::CardScript::parse(QStringLiteral("Name:Test Clone\nTypes:Creature Shapeshifter\nPT:0/0\n"
                                                "K:ETBReplacement:Copy:DBCopy:Optional\n"
                                                "SVar:DBCopy:DB$ Clone | Choices$ Creature.Other\n"))
            .faces[0];
    const rules::EtbCopySpec spec = rules::EtbCopySpec::parse(face);
    EXPECT_TRUE(spec.isReadable());
}

TEST(EffectEnterCopyReader, MarkerWithoutEffectRewriteDoesNotParseOnCardSelf)
{
    const rules::CardFace face =
        rules::CardScript::parse(
            QStringLiteral("Name:Test\nTypes:Enchantment\n"
                           "R:Event$ Moved | Destination$ Battlefield | ValidCard$ Card.Self | Layer$ Copy | "
                           "EffectEnterCopy$ True | RetiresEffect$ True\n"))
            .faces[0];
    ASSERT_FALSE(face.replacements.isEmpty());
    EXPECT_NE(rules::ReplacementSpec::parse(face, face.replacements[0]).kind,
              rules::ReplacementSpec::EffectEnterCopyLine);
}

// t8-958c: the edges of an Effect's enters-as-a-copy line.
TEST_F(EffectEnterCopyServerTest, APlaneswalkerEnteringAsACreatureCopyIsNoPlaneswalkerAndGetsNoLoyalty)
{
    // Control: without the Effect the same walker enters with its loyalty.
    const Server_Card *plain = enterTogether(players[0], {"Test Walker"}).first();
    ASSERT_EQ(plain->getCounter(plain->counterIdForType("loyalty")), 4);
    EXPECT_TRUE(plain->getCopyOf().isEmpty());

    Server_Card *bear = put(players[0], "Test Bear");
    makeEffect(bear);
    const Server_Card *walker = enterTogether(players[1], {"Test Walker"}).first();
    EXPECT_EQ(walker->getCopyOf(), QString("Test Bear"));
    EXPECT_EQ(walker->getPT(), QString("2/2"));
    EXPECT_EQ(walker->getCounter(walker->counterIdForType("loyalty")), 0);
    const rules::CardFacts facts = serverrules::factsOf(server.library, walker, true, false);
    EXPECT_TRUE(facts.types.contains(QStringLiteral("Creature")));
    EXPECT_FALSE(facts.types.contains(QStringLiteral("Planeswalker")));
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
}

TEST_F(EffectEnterCopyServerTest, TheChosenCreatureHavingLeftIsStillCopiedByItsLastKnownValues)
{
    Server_Card *bear = put(players[0], "Test Bear");
    makeEffect(bear);
    move(players[0], bear, ZoneNames::GRAVE);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    const Server_Card *giant = enterTogether(players[1], {"Test Giant"}).first();
    EXPECT_EQ(giant->getCopyOf(), QString("Test Bear"));
    EXPECT_EQ(giant->getPT(), QString("2/2"));
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
}

TEST_F(EffectEnterCopyServerTest, TheChosenCreatureLeftWithNoLastKnownRecordStaysManual)
{
    Server_Card *bear = put(players[0], "Test Bear");
    makeEffect(bear);
    bear->setPrototyped(true); // its copiable values are not carried (CR 718.3b), so none are recorded
    move(players[0], bear, ZoneNames::GRAVE);
    const Server_Card *giant = enterTogether(players[1], {"Test Giant"}).first();
    EXPECT_TRUE(giant->getCopyOf().isEmpty());
    EXPECT_EQ(game->getEffectStatics().size(), 0) << "the refused event still used the one-shot Effect up";
}

TEST_F(EffectEnterCopyServerTest, ATokenEnteringThroughThePreMovePlanCopiesAndStaysAToken)
{
    Server_Card *bear = put(players[0], "Test Bear");
    makeEffect(bear);
    GameEventStorage ges;
    Command_CreateToken token;
    token.set_zone(ZoneNames::TABLE);
    token.set_card_name("Test Elf");
    token.set_pt("1/1");
    ASSERT_EQ(players[1]->cmdCreateToken(token, rc, ges), Response::RespOk);
    Server_Card *made = zone(players[1], ZoneNames::TABLE)->getCards().last();
    made->setDestroyOnZoneChange(true); // a token
    ASSERT_TRUE(serverrules::factsOf(server.library, made, true).isToken);
    game->noteEntered(made);

    PreMoveEnterItem item;
    item.card = made;
    item.controller = players[1];
    item.displayName = made->getName();
    item.token = true;
    QList<EnterPlan> plans;
    const EnterBatch::AskFn ask = [](const PromptSpec &, QStringList &) { return false; };
    ASSERT_TRUE(EnterBatch::planPreMove(game, server.library, {item}, ask, plans));
    QList<ResolveUndoStep> undoSteps;
    EnterBatch::commitPreMove(game, server.library, {made}, {players[1]}, plans, ges, undoSteps);
    game->clearTriggerEvents();

    EXPECT_EQ(made->getCopyOf(), QString("Test Bear"));
    EXPECT_EQ(made->getPT(), QString("2/2"));
    EXPECT_TRUE(made->getZone() && made->getZone()->getName() == ZoneNames::TABLE);
    EXPECT_TRUE(serverrules::factsOf(server.library, made, true).isToken) << "a copy of a card is still a token";
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
}

TEST_F(EffectEnterCopyServerTest, ASecondCardInOnePreMoveBatchIsCopiedToo)
{
    Server_Card *bear = put(players[0], "Test Bear");
    makeEffect(bear);
    GameEventStorage ges;
    QList<Server_Card *> made;
    QList<Server_Player *> controllers;
    QList<PreMoveEnterItem> items;
    for (const char *name : {"Test Elf", "Test Giant"}) {
        Command_CreateToken token;
        token.set_zone(ZoneNames::TABLE);
        token.set_card_name(name);
        token.set_pt("1/1");
        ASSERT_EQ(players[1]->cmdCreateToken(token, rc, ges), Response::RespOk);
        Server_Card *card = zone(players[1], ZoneNames::TABLE)->getCards().last();
        card->setDestroyOnZoneChange(true);
        game->noteEntered(card);
        PreMoveEnterItem item;
        item.card = card;
        item.controller = players[1];
        item.displayName = card->getName();
        item.token = true;
        items.append(item);
        made.append(card);
        controllers.append(players[1]);
    }
    QList<EnterPlan> plans;
    const EnterBatch::AskFn ask = [](const PromptSpec &, QStringList &) { return false; };
    ASSERT_TRUE(EnterBatch::planPreMove(game, server.library, items, ask, plans));
    QList<ResolveUndoStep> undoSteps;
    EnterBatch::commitPreMove(game, server.library, made, controllers, plans, ges, undoSteps);
    game->clearTriggerEvents();

    EXPECT_EQ(made[0]->getCopyOf(), QString("Test Bear"));
    EXPECT_EQ(made[1]->getCopyOf(), QString("Test Bear")) << "one event: every matching card is copied";
    EXPECT_TRUE(game->getEffectStatics().isEmpty()) << "retired once, after the whole batch";
}

TEST_F(EffectEnterCopyServerTest, TenTokensThroughMysticReflectionUndoInOneStep)
{
    Server_Card *bear = put(players[0], "Test Bear");
    makeEffect(bear);
    game->clearResolveHistory();
    Server_Card *spell = putOnStack(players[0], "Test Ten Elves");
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(resolveSpell(players[0], spell), Response::RespOk);
    QList<Server_Card *> tokens;
    for (Server_Card *card : zone(players[0], ZoneNames::TABLE)->getCards()) {
        if (card->getDestroyOnZoneChange()) {
            tokens.append(card);
        }
    }
    ASSERT_EQ(tokens.size(), 10);
    for (const Server_Card *token : tokens) {
        EXPECT_EQ(token->getCopyOf(), QString("Test Bear"));
    }
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
    EXPECT_EQ(game->resolveRecordCount(), 1);

    ASSERT_EQ(undo(players[0]), Response::RespOk);
    EXPECT_TRUE(zone(players[0], ZoneNames::STACK)->getCards().contains(spell));
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 1) << "only the chosen bear is left";
    EXPECT_EQ(game->getEffectStatics().size(), 1) << "the one-shot Effect is back";
    EXPECT_FALSE(game->hasResolveHistory());
}

TEST_F(EffectEnterCopyServerTest, SixtyTokensThroughMysticReflectionStayUndoableWithTheSpell)
{
    Server_Card *bear = put(players[0], "Test Bear");
    makeEffect(bear);
    game->clearResolveHistory();
    Server_Card *spell = putOnStack(players[0], "Test Sixty Elves");
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(resolveSpell(players[0], spell), Response::RespOk);
    int tokens = 0;
    for (const Server_Card *card : zone(players[0], ZoneNames::TABLE)->getCards()) {
        if (card->getDestroyOnZoneChange()) {
            ++tokens;
            EXPECT_EQ(card->getCopyOf(), QString("Test Bear"));
        }
    }
    ASSERT_EQ(tokens, 60);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
    EXPECT_EQ(game->resolveRecordCount(), 1) << "the whole event is one entry, so the cap cannot drop the spell";

    ASSERT_EQ(undo(players[0]), Response::RespOk);
    EXPECT_TRUE(zone(players[0], ZoneNames::STACK)->getCards().contains(spell));
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 1);
    EXPECT_EQ(game->getEffectStatics().size(), 1);
    EXPECT_FALSE(game->hasResolveHistory());
}

TEST_F(EffectEnterCopyServerTest, MassMoveOfSeveralCardsThroughMysticReflectionUndoesInOneStep)
{
    Server_Card *chosen = put(players[1], "Test Bear");
    makeEffect(chosen);
    game->clearResolveHistory();
    const QList<Server_Card *> moved = enterTogether(players[0], {"Test Giant", "Test Elf", "Test Bear"});
    ASSERT_EQ(moved.size(), 3);
    for (const Server_Card *card : moved) {
        EXPECT_EQ(card->getZone()->getName(), QString(ZoneNames::TABLE));
        EXPECT_EQ(card->getCopyOf(), QString("Test Bear"));
    }
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
    EXPECT_EQ(game->resolveRecordCount(), 1) << "one mass move event is one entry";

    ASSERT_EQ(undo(players[0]), Response::RespOk);
    for (const Server_Card *card : moved) {
        EXPECT_EQ(card->getZone()->getName(), QString(ZoneNames::HAND));
        EXPECT_TRUE(card->getCopyOf().isEmpty());
    }
    EXPECT_EQ(game->getEffectStatics().size(), 1);
    EXPECT_FALSE(game->hasUndoEntries());
}

TEST_F(EffectEnterCopyServerTest, ManualTokenCreationThroughMysticReflectionUndoesInOneStep)
{
    Server_Card *bear = put(players[0], "Test Bear");
    makeEffect(bear);
    game->clearResolveHistory();
    GameCommand create;
    auto *cmd = create.MutableExtension(Command_CreateToken::ext);
    cmd->set_zone(ZoneNames::TABLE);
    cmd->set_card_name("Test Elf Token");
    cmd->set_token_script("test_elf_token");
    cmd->set_pt("1/1");
    cmd->set_destroy_on_zone_change(true);
    cmd->set_count(3);
    ASSERT_EQ(send(players[0], create), Response::RespOk);
    int tokens = 0;
    for (const Server_Card *card : zone(players[0], ZoneNames::TABLE)->getCards()) {
        if (card->getDestroyOnZoneChange()) {
            ++tokens;
            EXPECT_EQ(card->getCopyOf(), QString("Test Bear"));
        }
    }
    ASSERT_EQ(tokens, 3);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
    EXPECT_EQ(game->resolveRecordCount(), 1) << "the command is one entry";
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    EXPECT_FALSE(game->hasUndoEntries());
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 1) << "only the chosen bear is left";
    EXPECT_EQ(game->getEffectStatics().size(), 1);
}

TEST_F(EffectEnterCopyServerTest, AnOpponentsCreatureEnteringAlsoCopiesAndUndoRestoresIt)
{
    Server_Card *bear = put(players[0], "Test Bear");
    makeEffect(bear);
    game->clearResolveHistory(); // only what the entering event itself records is left to undo
    const Server_Card *elf = enterTogether(players[1], {"Test Elf"}).first();
    ASSERT_EQ(elf->getCopyOf(), QString("Test Bear"));
    ASSERT_EQ(game->resolveRecordCount(), 1) << "one event, one entry";
    ASSERT_EQ(undo(players[1]), Response::RespOk);
    EXPECT_FALSE(game->hasUndoEntries());
    EXPECT_TRUE(elf->getCopyOf().isEmpty());
    EXPECT_EQ(elf->getZone()->getName(), QString(ZoneNames::HAND)) << "one undo takes back the move and the copy";
    EXPECT_EQ(game->getEffectStatics().size(), 1);
}

// #4408 (CR 614.12 / 616.1c): a copy effect applied as a creature enters is that copy's enter event, so the copy's
// enters-tapped, devour and choice lines are the only ones planned, and the original card's are gone.
TEST_F(EffectEnterCopyServerTest, PreMoveEffectCopyMakesDiregrafGhoulAnUntappedBear)
{
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_NE(bear, nullptr);
    makeEffect(bear);
    Server_Card *ghoul = toStack(players[0], "Diregraf Ghoul");
    ASSERT_NE(ghoul, nullptr);
    resolve(players[0], ghoul);

    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().contains(ghoul));
    EXPECT_EQ(ghoul->getCopyOf(), QString("Test Bear"));
    EXPECT_EQ(ghoul->getPT(), QString("2/2"));
    EXPECT_FALSE(ghoul->getTapped()) << "Diregraf Ghoul's own enters-tapped line is not the copy's";
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
}

TEST_F(EffectEnterCopyServerTest, PreMoveEffectCopySkipsTheDevourQuestionAndSacrifice)
{
    Server_Card *food = put(players[0], "Test Bear");
    Server_Card *chosen = put(players[0], "Test Bear");
    ASSERT_NE(food, nullptr);
    ASSERT_NE(chosen, nullptr);
    ASSERT_NE(food, chosen);
    makeEffect(chosen);
    Server_Card *devourer = toStack(players[0], "Test Devourer");
    ASSERT_NE(devourer, nullptr);
    resolve(players[0], devourer);

    EXPECT_EQ(game->getPendingResolve(), nullptr) << "a Bear has no devour question";
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().contains(devourer));
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().contains(food)) << "nothing was sacrificed";
    EXPECT_EQ(devourer->getCopyOf(), QString("Test Bear"));
    EXPECT_EQ(devourer->getPT(), QString("2/2"));
    EXPECT_EQ(devourer->getCounter(devourer->counterIdForType("+1/+1")), 0);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
}

TEST_F(EffectEnterCopyServerTest, PreMoveEffectCopyUsesTheCopiedCardsEntersTappedLine)
{
    Server_Card *ghoul = put(players[0], "Diregraf Ghoul");
    ASSERT_NE(ghoul, nullptr);
    ASSERT_TRUE(ghoul->getTapped());
    makeEffect(ghoul);
    Server_Card *elf = toStack(players[0], "Test Elf");
    ASSERT_NE(elf, nullptr);
    resolve(players[0], elf);

    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().contains(elf));
    EXPECT_EQ(elf->getCopyOf(), QString("Diregraf Ghoul"));
    EXPECT_EQ(elf->getPT(), QString("2/2"));
    EXPECT_TRUE(elf->getTapped()) << "the copied creature itself enters tapped";
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
}

TEST_F(EffectEnterCopyServerTest, PreMoveEffectCopyLeavesNoEnterChoiceOfTheOriginalCard)
{
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_NE(bear, nullptr);
    makeEffect(bear);
    Server_Card *chooser = toStack(players[0], "Test Chooser");
    ASSERT_NE(chooser, nullptr);
    resolve(players[0], chooser);

    EXPECT_EQ(game->getPendingResolve(), nullptr) << "no choose-color question for the original card";
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().contains(chooser));
    EXPECT_EQ(chooser->getCopyOf(), QString("Test Bear"));
    EXPECT_EQ(chooser->getPT(), QString("2/2"));
    EXPECT_TRUE(chooser->getChosenColor().isEmpty());
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
}

TEST_F(EffectEnterCopyServerTest, AReturnedCreatureUsesTheEffectUpAndTheLaterTokenIsNotCopied)
{
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_NE(bear, nullptr);
    makeEffect(bear);
    Server_Card *returned = toHand(players[0], "Test Elf");
    ASSERT_NE(returned, nullptr);
    returned = move(players[0], returned, ZoneNames::GRAVE);
    ASSERT_NE(returned, nullptr);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    Server_Card *spell = toStack(players[0], "Test Return and Token");
    ASSERT_NE(spell, nullptr);
    {
        Command_CreateArrow arrow;
        arrow.set_start_player_id(players[0]->getPlayerId());
        arrow.set_start_zone(ZoneNames::STACK);
        arrow.set_start_card_id(spell->getId());
        arrow.set_target_player_id(players[0]->getPlayerId());
        arrow.set_target_zone(ZoneNames::GRAVE);
        arrow.set_target_card_id(returned->getId());
        GameEventStorage arrowEvents;
        ASSERT_EQ(players[0]->cmdCreateArrow(arrow, rc, arrowEvents), Response::RespOk);
    }
    resolve(players[0], spell);

    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().contains(returned));
    EXPECT_EQ(returned->getCopyOf(), QString("Test Bear"));
    EXPECT_EQ(returned->getPT(), QString("2/2"));
    QList<Server_Card *> tokens;
    for (Server_Card *card : zone(players[0], ZoneNames::TABLE)->getCards()) {
        if (card->getTokenScript() == QLatin1String("w_1_1_pilot_test")) {
            tokens.append(card);
        }
    }
    ASSERT_EQ(tokens.size(), 1);
    EXPECT_TRUE(tokens.first()->getCopyOf().isEmpty())
        << "the one-shot Effect was already used by the returned creature";
    EXPECT_EQ(tokens.first()->getPT(), QString("1/1"));
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
}

TEST_F(EffectEnterCopyServerTest, ACloneCastWhileTheEffectIsLiveStaysManualWithAReason)
{
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_NE(bear, nullptr);
    makeEffect(bear);
    Server_Card *clone = toStack(players[0], "Test Clone");
    ASSERT_NE(clone, nullptr);
    resolve(players[0], clone);

    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(clone->getCopyOf().isEmpty());
    EXPECT_EQ(clone->getPT(), QString("0/0"));
    EXPECT_TRUE(clone->getZone() && clone->getZone()->getName() == QLatin1String(ZoneNames::TABLE))
        << "not moved for zero toughness while the choice is manual";
    EXPECT_TRUE(game->getEffectStatics().isEmpty()) << "the refused event still used the one-shot Effect up";
    bool notice = false;
    for (const Event_GameLogNotice &n : noticesOf(Event_GameLogNotice::RESOLVE_REFUSED)) {
        notice = notice || QString::fromStdString(n.reason()).contains("order not chosen");
    }
    EXPECT_TRUE(notice);
}

// The command's Snapshot owns the enter work; a stackless trigger resolving in the same command gets only its own
// record, so the first undo takes back the trigger and leaves the copy/enemy Effect state alone.
TEST_F(EffectEnterCopyServerTest, HandMoveWithEffectCopyAndStaticTriggerUndoesTheTriggerFirst)
{
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_NE(bear, nullptr);
    Server_Card *watcher = put(players[0], "Test Static Watcher");
    ASSERT_NE(watcher, nullptr);
    makeEffect(bear);
    game->clearResolveHistory();
    const QString counter = QStringLiteral("+1/+1");
    const int watchBefore = watcher->getCounter(watcher->counterIdForType(counter));
    Server_Card *elf = toHand(players[0], "Test Elf");
    ASSERT_NE(elf, nullptr);
    elf = move(players[0], elf, ZoneNames::TABLE);
    ASSERT_NE(elf, nullptr);

    ASSERT_EQ(elf->getCopyOf(), QString("Test Bear"));
    ASSERT_EQ(elf->getPT(), QString("2/2"));
    ASSERT_TRUE(game->getEffectStatics().isEmpty());
    ASSERT_EQ(watcher->getCounter(watcher->counterIdForType(counter)), watchBefore + 1)
        << "the stackless trigger resolved in the same command";

    ASSERT_EQ(undo(players[0]), Response::RespOk);
    EXPECT_EQ(watcher->getCounter(watcher->counterIdForType(counter)), watchBefore)
        << "the first undo takes back only the trigger";
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().contains(elf));
    EXPECT_EQ(elf->getCopyOf(), QString("Test Bear")) << "the copy is still on the creature";
    EXPECT_TRUE(game->getEffectStatics().isEmpty()) << "the one-shot Effect is still used up";

    ASSERT_EQ(undo(players[0]), Response::RespOk);
    EXPECT_EQ(elf->getZone()->getName(), QString(ZoneNames::HAND));
    EXPECT_TRUE(elf->getCopyOf().isEmpty());
    EXPECT_EQ(game->getEffectStatics().size(), 1) << "the one-shot Effect is back";
    EXPECT_FALSE(game->hasUndoEntries());
}

TEST_F(EffectEnterCopyServerTest, DirectMoveEffectCopyUsesTheCopyForEveryMatchingEntry)
{
    Server_Card *food = put(players[0], "Test Bear");
    Server_Card *chosen = put(players[0], "Test Bear");
    ASSERT_NE(food, nullptr);
    ASSERT_NE(chosen, nullptr);
    ASSERT_NE(food, chosen);
    makeEffect(chosen);

    const QList<Server_Card *> cards = enterTogether(players[0], {"Diregraf Ghoul", "Test Devourer", "Test Chooser"});
    ASSERT_EQ(cards.size(), 3);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    for (Server_Card *card : cards) {
        EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().contains(card));
        EXPECT_EQ(card->getCopyOf(), QString("Test Bear")) << card->getName().toStdString();
        EXPECT_EQ(card->getPT(), QString("2/2"));
        EXPECT_FALSE(card->getTapped());
        EXPECT_EQ(card->getCounter(card->counterIdForType("+1/+1")), 0);
        EXPECT_TRUE(card->getChosenColor().isEmpty());
    }
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().contains(food)) << "nothing was sacrificed";
    EXPECT_TRUE(game->getEffectStatics().isEmpty()) << "the one-shot Effect is retired once";
}

namespace
{

/// #4793 (CR 707.2, 608.2h): what is copied as a permanent enters is read as it is, a token and a copy included.
class CopyOriginEnterTest : public EffectEnterCopyServerTest
{
protected:
    /// A token on player A's battlefield; with @p mods it is a token copy of Test Legend Bear.
    Server_Card *makeToken(const CardRulesState::CopyMods &mods = {})
    {
        const bool copy = !mods.isEmpty();
        GameEventStorage ges;
        Server_Card *token = players[0]->createTokenCard(
            zone(players[0], ZoneNames::TABLE),
            copy ? TokenCardRef("Test Legend Bear") : TokenCardRef("Test Elf Token", QString(), "test_elf_token"), 0, 0,
            QString(), true, ges, false, "g", copy ? "2/2" : "1/1");
        if (copy) {
            token->setCopyOf("Test Legend Bear");
            token->setCopyMods(mods);
        }
        return token;
    }
    /// Ratadrabik of Urborg's exceptions: not legendary, a 2/2 black Zombie in addition.
    static CardRulesState::CopyMods zombie()
    {
        CardRulesState::CopyMods mods;
        mods.nonLegendary = true;
        mods.addTypes = QStringList{"Zombie"};
        mods.addColors = QStringList{"Black"};
        mods.setsPower = mods.setsToughness = true;
        mods.power = mods.toughness = 2;
        return mods;
    }
    std::string look(const Server_Card *card)
    {
        rules::CardFacts facts = serverrules::factsOf(server.library, card, true);
        facts.types.sort();
        facts.colors.sort();
        return QStringLiteral("%1 | %2 | %3")
            .arg(facts.types.join(' '), facts.colors.join(' '), card->getPT())
            .toStdString();
    }
    /// @p name enters on player B's side, by resolving (@p cast: asked before the move) or moved by hand (after it),
    /// and copies the option labelled @p choice.
    Server_Card *enterCopying(const QString &name, const QString &choice, bool cast)
    {
        Server_Card *card = nullptr;
        if (cast) {
            card = putOnStack(players[1], name);
            EXPECT_EQ(resolveSpell(players[1], card), Response::RespOk);
        } else {
            card = put(players[1], name);
        }
        const PendingResolve *pending = game->getPendingResolve();
        if (!pending) {
            ADD_FAILURE() << name.toStdString() << " asked nothing";
            return card;
        }
        for (int i = 0; i < pending->spec.options.size(); ++i) {
            if (pending->spec.options[i].label == choice) {
                EXPECT_EQ(answer(players[1], {unsigned(i)}), Response::RespOk);
                return card;
            }
        }
        ADD_FAILURE() << choice.toStdString() << " is not offered";
        return card;
    }
};

TEST_F(CopyOriginEnterTest, CloneEntersAsAScriptToken)
{
    for (const bool cast : {true, false}) {
        SCOPED_TRACE(cast ? "cast" : "moved");
        Server_Card *token = makeToken();
        Server_Card *clone = enterCopying("Clone", token->getName(), cast);
        EXPECT_EQ(look(clone), "Creature Elf | Green | 1/1");
        EXPECT_EQ(clone->getCopyMods().copyTokenScript, QString("test_elf_token"));
        EXPECT_FALSE(serverrules::factsOf(server.library, clone, true).isToken) << "a copy of a token is a card";
        ASSERT_EQ(undo(players[1]), Response::RespOk);
        EXPECT_TRUE(clone->getCopyOf().isEmpty());
        EXPECT_TRUE(clone->getCopyMods().copyTokenScript.isEmpty());
        move(players[1], clone, ZoneNames::EXILE);
    }
}

TEST_F(CopyOriginEnterTest, ExceptionsOfTheCopiedTokenComeAlongUnderTheNewOnes)
{
    for (const bool cast : {true, false}) {
        SCOPED_TRACE(cast ? "cast" : "moved");
        Server_Card *token = makeToken(zombie());
        Server_Card *morph = enterCopying("Phyrexian Metamorph", token->getName(), cast);
        EXPECT_EQ(look(morph), "Artifact Bear Creature Zombie | Black Green | 2/2") << "not legendary";
        // A copy of that copy, itself a card.
        Server_Card *clone = enterCopying("Clone", morph->getName(), cast);
        EXPECT_EQ(look(clone), look(morph));
        EXPECT_EQ(clone->getCopyMods(), morph->getCopyMods());
        ASSERT_EQ(undo(players[1]), Response::RespOk);
        EXPECT_TRUE(clone->getCopyOf().isEmpty());
        EXPECT_TRUE(clone->getCopyMods().isEmpty());
        for (Server_Card *card : {clone, morph}) {
            move(players[1], card, ZoneNames::EXILE);
        }
        move(players[0], token, ZoneNames::EXILE);
    }
}

TEST_F(CopyOriginEnterTest, WhatTheServerCannotCopyIsNamedAsLeftOut)
{
    put(players[0], "Test Bear");
    Server_Card *hidden = put(players[0], "Test Giant");
    for (const bool cast : {true, false}) {
        SCOPED_TRACE(cast ? "cast" : "moved");
        for (const bool faceDown : {true, false}) {
            hidden->setFaceDown(faceDown);
            Server_Card *clone = cast ? putOnStack(players[1], "Clone") : put(players[1], "Clone");
            if (cast) {
                ASSERT_EQ(resolveSpell(players[1], clone), Response::RespOk);
            }
            const PendingResolve *pending = game->getPendingResolve();
            ASSERT_NE(pending, nullptr);
            EXPECT_EQ(pending->spec.options.size(), faceDown ? 1 : 2);
            EXPECT_EQ(pending->spec.text.contains("is not listed"), faceDown);
            EXPECT_FALSE(pending->spec.text.contains("Giant")) << "what is face down stays secret";
            ASSERT_EQ(answer(players[1], {}), Response::RespOk); // declined: a 0/0
        }
    }
}

TEST_F(CopyOriginEnterTest, AnEffectsCopyTakesATokensValuesAlsoOnceItIsGone)
{
    for (const bool gone : {false, true}) {
        SCOPED_TRACE(gone ? "gone" : "there");
        Server_Card *token = makeToken(zombie());
        makeEffect(token);
        if (gone) {
            move(players[0], token, ZoneNames::GRAVE);
        }
        Server_Card *giant = enterTogether(players[1], {"Test Giant"}).first();
        EXPECT_EQ(look(giant), "Bear Creature Zombie | Black Green | 2/2");
        const gamestate::GameStateSnapshot after = gamestate::GameStateSnapshot::capture(game);
        ASSERT_EQ(undo(players[1]), Response::RespOk);
        EXPECT_TRUE(giant->getCopyMods().isEmpty());
        ASSERT_EQ(game->getEffectStatics().size(), 1);
        EXPECT_EQ(bool(game->getEffectStatics().first().leftCopyOrigin), gone);
        EXPECT_FALSE(after.sameAs(gamestate::GameStateSnapshot::capture(game)));
        // The effect is back and still knows what to copy.
        move(players[1], giant, ZoneNames::TABLE);
        EXPECT_EQ(look(giant), "Bear Creature Zombie | Black Green | 2/2");
        EXPECT_TRUE(game->getEffectStatics().isEmpty());
        move(players[1], giant, ZoneNames::EXILE);
    }
}

} // namespace
