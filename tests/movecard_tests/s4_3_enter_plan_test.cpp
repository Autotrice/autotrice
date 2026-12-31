/** @file s4_3_enter_plan_test.cpp
 *  @brief S4-3 EnterPlan & CR 616.1f loop: EnterPlan, CR 616.1c/d->616.1e->616.1f re-evaluation, F2-6 Tapped$/
 *         WithCounters$ ordering, CR 616.1g doubled token copy choices, undoResolve atomicity, and fallback paths.
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "movecard_test_fixture.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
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

using movecard_test::QuietRng;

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
    {"devourer", "Name:Test Devourer\nManaCost:3 R\nTypes:Creature Dragon\nPT:0/0\nK:Devour:2\n"},
    {"doubler", "Name:Test Token Doubler\nManaCost:4 G\nTypes:Enchantment\n"
                "R:Event$ CreateToken | ActiveZones$ Battlefield | ValidToken$ Creature.YouCtrl | ReplaceWith$ Twice\n"
                "SVar:Twice:DB$ ReplaceToken | Type$ Amount | Amount$ Twice\n"},
    {"mirror", "Name:Test Mirror\nManaCost:U\nTypes:Sorcery\nA:SP$ CopyPermanent | ValidTgts$ Creature\n"},
    {"chooser", "Name:Test Color Spirit\nManaCost:2 W\nTypes:Creature Angel\nPT:2/2\n"
                "K:ETBReplacement:Other:ChooseColor\nSVar:ChooseColor:DB$ ChooseColor | Defined$ You\n"
                "K:etbCounter:P1P1:1\n"
                "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ "
                "TrigGain | TriggerDescription$ enters\nSVar:TrigGain:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"},
    {"clone", "Name:Test Clone\nManaCost:3 U\nTypes:Creature Shapeshifter\nPT:0/0\n"
              "K:ETBReplacement:Copy:DBCopy:Optional\nSVar:DBCopy:DB$ Clone | Choices$ Creature.Other\n"},
    {"envclone", "Name:Test Env Clone\nManaCost:3 U\nTypes:Creature Shapeshifter\nPT:0/0\n"
                 "K:ETBReplacement:Copy:DBCopy:Optional\nSVar:DBCopy:DB$ Clone | Choices$ Enchantment.Other\n"},
    {"graveclone", "Name:Test Grave Clone\nManaCost:3 B\nTypes:Creature Shapeshifter\nPT:0/0\n"
                   "K:ETBReplacement:Copy:DBCopy:Optional\n"
                   "SVar:DBCopy:DB$ Clone | Choices$ Creature.Other | ChoiceZone$ Graveyard\n"},
    {"tappedclone", "Name:Test Tapped Clone\nManaCost:3 U\nTypes:Creature Shapeshifter\nPT:0/0\n"
                    "K:ETBReplacement:Copy:DBCopy:Optional\n"
                    "SVar:DBCopy:DB$ Clone | Choices$ Creature.Other | IntoPlayTapped$ True\n"},
    {"shock",
     "Name:Test Shock\nManaCost:no cost\nTypes:Land Island Swamp\n"
     "R:Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplaceWith$ DBTap | ReplacementResult$ "
     "Updated | Description$ As CARDNAME enters, you may pay 2 life.\n"
     "SVar:DBTap:DB$ Tap | ETB$ True | Defined$ Self | UnlessCost$ PayLife<2> | UnlessPayer$ You\n"},
    {"landclone", "Name:Test Land Clone\nManaCost:2\nTypes:Artifact\n"
                  "K:ETBReplacement:Copy:DBCopy:Optional\nSVar:DBCopy:DB$ Clone | Choices$ Land.Other\n"},
    {"untapper", "Name:Test Untapper\nManaCost:2 G\nTypes:Enchantment\n"
                 "R:Event$ Moved | ValidCard$ Land.YouCtrl | Destination$ Battlefield | ReplaceWith$ ETBUntapped | "
                 "ReplacementResult$ Updated | ActiveZones$ Battlefield\n"
                 "SVar:ETBUntapped:DB$ Untap | ETB$ True | Defined$ ReplacedCard\n"},
    {"cruntapper", "Name:Test Creature Untapper\nManaCost:2 G\nTypes:Enchantment\n"
                   "R:Event$ Moved | ValidCard$ Creature.YouCtrl | Destination$ Battlefield | ReplaceWith$ ETBUntapped "
                   "| ReplacementResult$ Updated | ActiveZones$ Battlefield\n"
                   "SVar:ETBUntapped:DB$ Untap | ETB$ True | Defined$ ReplacedCard\n"},
    {"foxhydra", "Name:Test Fox Hydra\nManaCost:2 W\nTypes:Creature Fox\nPT:0/0\n"
                 "K:etbCounter:P1P1:3\n"
                 "R:Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplaceWith$ SelfTapped | "
                 "ReplacementResult$ Updated\nSVar:SelfTapped:DB$ Tap | Defined$ Self | ETB$ True\n"
                 "K:ETBReplacement:Other:DBPrepare\n"
                 "SVar:DBPrepare:DB$ AlterAttribute | Attributes$ Prepared\n"
                 "AlternateMode:Prepare\nALTERNATE\n\n"
                 "Name:Test Fox Hop\nManaCost:W\nTypes:Instant\nA:SP$ Pump | ValidTgts$ Creature | KW$ Flying\n"},
    {"walker", "Name:Test Walker\nManaCost:3 W\nTypes:Legendary Planeswalker Tester\nLoyalty:3\n"},
    {"permclone", "Name:Test Perm Clone\nManaCost:3 U\nTypes:Artifact\n"
                  "K:ETBReplacement:Copy:DBCopy:Optional\nSVar:DBCopy:DB$ Clone | Choices$ Permanent.Other\n"},
    {"hydra", "Name:Test Hydra\nManaCost:2 G\nTypes:Creature Hydra\nPT:0/0\nK:etbCounter:P1P1:3\n"},
    {"vivid", "Name:Test Vivid\nManaCost:no cost\nTypes:Land\n"
              "R:Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplaceWith$ LandTapped | "
              "ReplacementResult$ Updated\n"
              "SVar:LandTapped:DB$ Tap | Defined$ Self | ETB$ True | SubAbility$ DBAddCounter\n"
              "SVar:DBAddCounter:DB$ PutCounter | ETB$ True | Defined$ Self | CounterType$ CHARGE | CounterNum$ 2\n"},
    {"saga", "Name:Test Saga\nManaCost:2\nTypes:Enchantment Saga\nK:Chapter:3:DBOne,DBTwo,DBThree\n"
             "SVar:DBOne:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"
             "SVar:DBTwo:DB$ GainLife | Defined$ You | LifeAmount$ 2\n"
             "SVar:DBThree:DB$ GainLife | Defined$ You | LifeAmount$ 3\n"},
    {"watcher", "Name:Test Watcher\nManaCost:2\nTypes:Enchantment\n"
                "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature,Land | "
                "TriggerZones$ Battlefield | Execute$ TrigGain | TriggerDescription$ any\n"
                "SVar:TrigGain:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"},
    {"fetchtapped",
     "Name:Test Fetch Tapped\nManaCost:1 G\nTypes:Sorcery\n"
     "A:SP$ ChangeZone | Origin$ Library | Destination$ Battlefield | ChangeType$ Land | Tapped$ True\n"},
    {"raisecounters", "Name:Test Raise With Counters\nManaCost:2 B\nTypes:Sorcery\n"
                      "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | TargetMin$ 1 | TargetMax$ 1 "
                      "| ValidTgts$ Creature,Planeswalker | WithCountersType$ P1P1 | WithCountersAmount$ 2\n"},
    {"raiseall", "Name:Test Raise All\nManaCost:2 B\nTypes:Sorcery\n"
                 "A:SP$ ChangeZoneAll | ChangeType$ Creature | Origin$ Graveyard | Destination$ Battlefield | "
                 "GainControl$ True\n"},
    {"raisecharge", "Name:Test Raise With Charge\nManaCost:2 G\nTypes:Sorcery\n"
                    "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | TargetMin$ 1 | TargetMax$ 1 | "
                    "ValidTgts$ Land | WithCountersType$ CHARGE | WithCountersAmount$ 2\n"},
    {"returndfc", "Name:Test Return DFC\nManaCost:2 W\nTypes:Sorcery\n"
                  "A:SP$ ChangeZone | Origin$ Battlefield | Destination$ Exile | TargetMin$ 1 | TargetMax$ 1 | "
                  "ValidTgts$ Card | RememberChanged$ True | SubAbility$ DBReturn\n"
                  "SVar:DBReturn:DB$ ChangeZone | Defined$ Remembered | Origin$ Exile | Destination$ Battlefield | "
                  "Transformed$ True | Tapped$ True\n"},
    {"dfc", "Name:Test Seed\nManaCost:1 G\nTypes:Enchantment\n"
            "AlternateMode:DoubleFaced\n\nALTERNATE\n\n"
            "Name:Test Sprout\nManaCost:no cost\nTypes:Creature Elemental\nPT:0/0\n"
            "K:etbCounter:P1P1:2\n"
            "K:ETBReplacement:Other:ChooseColor\nSVar:ChooseColor:DB$ ChooseColor | Defined$ You\n"},
    {"twodevour", "Name:Test Two Devour\nManaCost:3 R\nTypes:Creature Dragon\nPT:2/2\nK:Devour:1\nK:Devour:2\n"},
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
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class S43EnterPlanTest : public ::testing::Test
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

    Response::ResponseCode send(const GameCommand &command, int player = 0)
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode code = players[player]->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return code;
    }

    Server_Card *aim(const char *spellName, const QList<Server_Card *> &targets, int player = 0)
    {
        Server_Card *spell = put(players[player], spellName, ZoneNames::STACK);
        for (const Server_Card *target : targets) {
            Command_CreateArrow arrow;
            arrow.set_start_player_id(players[player]->getPlayerId());
            arrow.set_start_zone(ZoneNames::STACK);
            arrow.set_start_card_id(spell->getId());
            arrow.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
            arrow.set_target_zone(target->getZone()->getName().toStdString());
            arrow.set_target_card_id(target->getId());
            ResponseContainer rc(0);
            GameEventStorage ges;
            EXPECT_EQ(players[player]->cmdCreateArrow(arrow, rc, ges), Response::RespOk);
        }
        return spell;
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

    void resolve(const Server_Card *card, int player = 0)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        ASSERT_EQ(send(command, player), Response::RespOk);
    }

    void undo(int player = 0)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        ASSERT_EQ(send(command, player), Response::RespOk);
    }

    void answer(const QStringList &labels, int player = -1)
    {
        const PendingResolve *pending = game->getPendingResolve();
        ASSERT_NE(pending, nullptr);
        const int who = player >= 0 ? player : pending->responderId;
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
        ASSERT_EQ(send(command, who), Response::RespOk);
    }

    void cancel()
    {
        const PendingResolve *pending = game->getPendingResolve();
        ASSERT_NE(pending, nullptr);
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_PromptResponse::ext);
        cmd->set_prompt_id(pending->promptId);
        cmd->set_cancel(true);
        ASSERT_EQ(send(command, pending->responderId), Response::RespOk);
    }

    void letItTimeOut()
    {
        const PendingResolve *pending = game->getPendingResolve();
        ASSERT_NE(pending, nullptr);
        const int promptId = pending->promptId;
        for (int i = 0; i < 10 && game->getPendingResolve() && game->getPendingResolve()->promptId == promptId; ++i) {
            QMetaObject::invokeMethod(game, "pingClockTimeout", Qt::DirectConnection);
        }
    }

    static int counter(const Server_Card *card, const QString &type)
    {
        return card->getCounters().value(card->counterIdForType(type), 0);
    }

    QList<Event_GameLogNotice> noticesOf(int player, Event_GameLogNotice::NoticeType type) const
    {
        QList<Event_GameLogNotice> out;
        for (const auto &n : uis[player]->notices) {
            if (n.notice_type() == type) {
                out.append(n);
            }
        }
        return out;
    }
};

// CR 616.1g: Doubled token copies of a permanent that chooses a color each run their own EnterPlan choice.
TEST_F(S43EnterPlanTest, DoubledTokenCopiesOfChooserEachRunOwnChoiceAndUndoCleanly)
{
    startGame();
    put(players[0], "Test Token Doubler");
    Server_Card *spirit = put(players[1], "Test Color Spirit");
    Server_Card *mirror = aim("Test Mirror", {spirit});
    resolve(mirror);

    QList<Server_Card *> tokens;
    for (Server_Card *card : zone(players[0], ZoneNames::TABLE)->getCards()) {
        if (!card->getTokenScript().isEmpty() || !card->getCopyOf().isEmpty()) {
            tokens.append(card);
        }
    }
    ASSERT_EQ(tokens.size(), 2);
    EXPECT_TRUE(zone(players[0], ZoneNames::STACK)->getCards().isEmpty());
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(game->getPendingResolve()->enterChoice);
    EXPECT_EQ(game->getPendingResolve()->cardId, tokens[0]->getId());

    answer({"Blue"});
    EXPECT_EQ(tokens[0]->getChosenColor(), QStringLiteral("Blue"));
    EXPECT_TRUE(tokens[1]->getChosenColor().isEmpty());
    EXPECT_EQ(counter(tokens[0], QStringLiteral("P1P1")), 1);
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 1);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(game->getPendingResolve()->enterChoice);
    EXPECT_EQ(game->getPendingResolve()->cardId, tokens[1]->getId());

    answer({"Red"});
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(tokens[0]->getChosenColor(), QStringLiteral("Blue"));
    EXPECT_EQ(tokens[1]->getChosenColor(), QStringLiteral("Red"));
    EXPECT_EQ(counter(tokens[1], QStringLiteral("P1P1")), 1);
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 2);

    undo(); // undoes Token 2 choice + counters + trigger
    EXPECT_TRUE(tokens[1]->getChosenColor().isEmpty());
    EXPECT_EQ(counter(tokens[1], QStringLiteral("P1P1")), 0);
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 1);
    EXPECT_EQ(tokens[0]->getChosenColor(), QStringLiteral("Blue"));

    undo(); // undoes Token 1 choice + counters + trigger
    EXPECT_TRUE(tokens[0]->getChosenColor().isEmpty());
    EXPECT_EQ(counter(tokens[0], QStringLiteral("P1P1")), 0);
    EXPECT_TRUE(zone(players[0], ZoneNames::STACK)->getCards().isEmpty());

    undo(); // undoes Test Mirror and removes both tokens
    for (Server_Card *card : zone(players[0], ZoneNames::TABLE)->getCards()) {
        EXPECT_TRUE(card->getCopyOf().isEmpty());
    }
}

// CR 616.1c -> 616.1e -> 616.1f: Clone copying a Shockland re-evaluates UnlessPayLife; decline and pay both undo
// cleanly.
TEST_F(S43EnterPlanTest, CopyToShocklandReEvaluatesUnlessPayLifeAndUndoesAtomically)
{
    startGame();
    put(players[1], "Test Shock");
    put(players[1], "Test Watcher");

    Server_Card *cloneDecline = put(players[0], "Test Land Clone", ZoneNames::HAND);
    drag(cloneDecline, ZoneNames::TABLE);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answer({"Test Shock"});

    // Second CR 616.1f prompt opens immediately; watcher trigger still waits until settled.
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->enterTapUnlessLife, 2);
    EXPECT_TRUE(zone(players[1], ZoneNames::STACK)->getCards().isEmpty());

    answer({"Enter tapped"});
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(cloneDecline->getCopyOf(), QStringLiteral("Test Shock"));
    EXPECT_TRUE(cloneDecline->getTapped());
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    EXPECT_EQ(zone(players[1], ZoneNames::STACK)->getCards().size(), 1);

    // One undo takes back the tap, trigger offer, and Copy together cleanly.
    undo();
    EXPECT_TRUE(cloneDecline->getCopyOf().isEmpty());
    EXPECT_FALSE(cloneDecline->getTapped());
    EXPECT_TRUE(zone(players[1], ZoneNames::STACK)->getCards().isEmpty());

    // Now copy again and pay 2 life.
    Server_Card *clonePay = put(players[0], "Test Land Clone", ZoneNames::HAND);
    drag(clonePay, ZoneNames::TABLE);
    answer({"Test Shock"});
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answer({"Pay 2 life"});
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_FALSE(clonePay->getTapped());
    EXPECT_EQ(players[0]->getLifeTotal(), 38);
    EXPECT_EQ(zone(players[1], ZoneNames::STACK)->getCards().size(), 1);
}

// CR 616.1c -> 616.1e -> 616.1f: 0/0 Clone copies a 0/0 creature with etbCounter, SelfEntersTapped, and Prepared;
// survives SBA and undoResolve atomically reverts counters, tap, prepared, and copy.
TEST_F(S43EnterPlanTest, CopyToPreparedHydraTapSurvivesSbaAndUndoesAtomically)
{
    startGame();
    put(players[1], "Test Fox Hydra");
    Server_Card *clone = put(players[0], "Test Clone", ZoneNames::HAND);
    drag(clone, ZoneNames::TABLE);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answer({"Test Fox Hydra"});
    EXPECT_EQ(game->getPendingResolve(), nullptr);

    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().contains(clone));
    EXPECT_EQ(clone->getCopyOf(), QStringLiteral("Test Fox Hydra"));
    EXPECT_EQ(counter(clone, QStringLiteral("P1P1")), 3);
    EXPECT_TRUE(clone->getTapped());
    EXPECT_TRUE(clone->isPrepared());
    EXPECT_TRUE(clone->getEtbReplacementApplied());

    undo();
    EXPECT_TRUE(clone->getCopyOf().isEmpty());
    EXPECT_EQ(counter(clone, QStringLiteral("P1P1")), 0);
    EXPECT_FALSE(clone->getTapped());
    EXPECT_FALSE(clone->isPrepared());
}

// CR 616.1c -> 616.1e -> 616.1f + CR 614.5: Clone copying a Color Spirit re-evaluates ChooseColor and etbCounter.
TEST_F(S43EnterPlanTest, CopyToChooserReEvaluatesColorChoiceAndAppliesLinesOnce)
{
    startGame();
    put(players[1], "Test Color Spirit");
    Server_Card *clone = put(players[0], "Test Clone", ZoneNames::HAND);
    drag(clone, ZoneNames::TABLE);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answer({"Test Color Spirit"});

    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(game->getPendingResolve()->enterChoice);
    EXPECT_TRUE(zone(players[0], ZoneNames::STACK)->getCards().isEmpty());

    answer({"Green"});
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(clone->getChosenColor(), QStringLiteral("Green"));
    EXPECT_EQ(counter(clone, QStringLiteral("P1P1")), 1);
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 1);
}

// CR 616.1c -> CR 616.1c: Grave Clone copying a Clone in graveyard chains into copying a creature on the battlefield.
TEST_F(S43EnterPlanTest, CopyToAnotherCopyAppliesEachCopyLineOnce)
{
    startGame();
    put(players[1], "Test Bear");
    put(players[1], "Test Clone", ZoneNames::GRAVE);
    Server_Card *graveClone = put(players[0], "Test Grave Clone", ZoneNames::HAND);
    drag(graveClone, ZoneNames::TABLE);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answer({"Test Clone"});

    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_FALSE(game->getPendingResolve()->enterChoice);
    answer({"Test Bear"});

    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(graveClone->getCopyOf(), QStringLiteral("Test Bear"));
}

// CR 614.12a: the choice is made before anything enters, so a creature card that one effect returns together with Body
// Double is still in its graveyard and can be copied. (CR 614.13a is only about a choice that moves the chosen card.)
TEST_F(S43EnterPlanTest, GraveyardCopyMayChooseACardThatEntersWithIt)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::GRAVE);
    Server_Card *graveClone = put(players[0], "Test Grave Clone", ZoneNames::GRAVE);
    resolve(put(players[0], "Test Raise All", ZoneNames::STACK));
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->spec.options.size(), 1) << "not itself";
    answer({"Test Bear"});
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(bear->getZone()->getName(), QString(ZoneNames::TABLE));
    EXPECT_EQ(graveClone->getZone()->getName(), QString(ZoneNames::TABLE));
    EXPECT_EQ(graveClone->getCopyOf(), QStringLiteral("Test Bear"));
    undo();
    EXPECT_TRUE(graveClone->getCopyOf().isEmpty());
    EXPECT_EQ(graveClone->getZone()->getName(), QString(ZoneNames::GRAVE));
}

// CR 616.1c -> 616.1e -> 616.1f: Clone copying a 0/0 Devourer prompts to sacrifice and survives SBA with +1/+1
// counters.
TEST_F(S43EnterPlanTest, CopyToDevourerReEvaluatesSacrificePrompt)
{
    startGame();
    put(players[1], "Test Devourer");
    Server_Card *fodder = put(players[0], "Test Bear");
    Server_Card *clone = put(players[0], "Test Clone", ZoneNames::HAND);
    drag(clone, ZoneNames::TABLE);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answer({"Test Devourer"});

    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(game->getPendingResolve()->enterDevour);
    answer({"Test Bear"});

    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_FALSE(zone(players[0], ZoneNames::TABLE)->getCards().contains(fodder));
    EXPECT_EQ(counter(clone, QStringLiteral("P1P1")), 2);
}

// F2-6 + CR 616.1c: IntoPlayTapped$ True folds into orderReplacements so EntersUntappedLine untaps it cleanly.
TEST_F(S43EnterPlanTest, IntoPlayTappedCloneEntersUntappedWithUntapper)
{
    startGame();
    put(players[0], "Test Creature Untapper");
    put(players[1], "Test Bear");
    Server_Card *tappedClone = put(players[0], "Test Tapped Clone", ZoneNames::HAND);
    drag(tappedClone, ZoneNames::TABLE);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answer({"Test Bear"});

    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(tappedClone->getCopyOf(), QStringLiteral("Test Bear"));
    EXPECT_FALSE(tappedClone->getTapped());
}

// CR 616.1d -> 616.1e -> 616.1f + F2-6: Permanent entering Transformed$ True | Tapped$ True under Creature Untapper
// enters back-face-up, evaluates ChooseColor and etbCounter from the back face, and enters untapped.
TEST_F(S43EnterPlanTest, TransformedBackFaceEvaluatesChoicesCountersAndUntappedLine)
{
    startGame();
    put(players[0], "Test Creature Untapper");
    Server_Card *dfc = put(players[0], "Test Seed");
    Server_Card *spell = aim("Test Return DFC", {dfc});
    resolve(spell);

    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::PickMode);
    answer({"White"});

    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(dfc->getActiveFace(), QStringLiteral("Test Sprout"));
    EXPECT_EQ(dfc->getChosenColor(), QStringLiteral("White"));
    EXPECT_EQ(counter(dfc, QStringLiteral("P1P1")), 2);
    EXPECT_FALSE(dfc->getTapped()); // Test Creature Untapper overrode Transformed$ True | Tapped$ True
}

// F2-6: Effect-originating Tapped$ folds into orderReplacements so EntersUntappedLine overrides it cleanly.
TEST_F(S43EnterPlanTest, EffectTappedShockWithUntapperEntersUntappedWithoutAsking)
{
    startGame();
    put(players[0], "Test Untapper");
    Server_Card *fetch = put(players[0], "Test Fetch Tapped", ZoneNames::STACK);
    resolve(fetch);

    ASSERT_NE(game->getPendingResolve(), nullptr); // library search pick
    answer({"Test Shock"});

    // Should enter untapped without ever asking PayLife for Test Shock!
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    Server_Card *shock = nullptr;
    for (Server_Card *c : zone(players[0], ZoneNames::TABLE)->getCards()) {
        if (c->getName() == QStringLiteral("Test Shock")) {
            shock = c;
        }
    }
    ASSERT_NE(shock, nullptr);
    EXPECT_FALSE(shock->getTapped());
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
}

// F2-6 / CR 614.5: Effect-originating WithCounters$ adds onto etbCounter and Vivid CHARGE counters, and Copy ->
// Planeswalker adds loyalty counters and undoes cleanly.
TEST_F(S43EnterPlanTest, EffectWithCountersAddsCleanlyAndCopyPlaneswalkerGetsLoyalty)
{
    startGame();
    Server_Card *hydra = put(players[0], "Test Hydra", ZoneNames::GRAVE);
    Server_Card *raiseHydra = aim("Test Raise With Counters", {hydra});
    resolve(raiseHydra);
    EXPECT_EQ(counter(hydra, QStringLiteral("P1P1")), 5); // 2 from WithCounters + 3 from etbCounter

    Server_Card *vivid = put(players[0], "Test Vivid", ZoneNames::GRAVE);
    Server_Card *raiseVivid = aim("Test Raise With Charge", {vivid});
    resolve(raiseVivid);
    EXPECT_EQ(counter(vivid, QStringLiteral("CHARGE")), 4); // 2 from WithCounters + 2 from Vivid SelfEntersTapped
    EXPECT_TRUE(vivid->getTapped());

    put(players[1], "Test Walker");
    Server_Card *walkerClone = put(players[0], "Test Perm Clone", ZoneNames::HAND);
    drag(walkerClone, ZoneNames::TABLE);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answer({"Test Walker"});
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(counter(walkerClone, QStringLiteral("loyalty")), 3);

    undo();
    EXPECT_TRUE(walkerClone->getCopyOf().isEmpty());
    EXPECT_EQ(counter(walkerClone, QStringLiteral("loyalty")), 0);
}

// CR 616.1c -> 616.1f Saga: Clone copying a Saga gains its lore counter, offers Chapter I, and undoes together.
TEST_F(S43EnterPlanTest, CopyToSagaOffersChapterAndUndoesCleanly)
{
    startGame();
    put(players[1], "Test Saga");
    Server_Card *clone = put(players[0], "Test Env Clone", ZoneNames::HAND);
    drag(clone, ZoneNames::TABLE);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answer({"Test Saga"});

    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(counter(clone, QStringLiteral("lore")), 1);
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 1);

    undo();
    EXPECT_TRUE(clone->getCopyOf().isEmpty());
    EXPECT_EQ(counter(clone, QStringLiteral("lore")), 0);
    EXPECT_TRUE(zone(players[0], ZoneNames::STACK)->getCards().isEmpty());
}

// Unanswered fallback paths: cancel/timeout during post-Copy Shock taps land; timeout on mandatory Choose logs notice.
TEST_F(S43EnterPlanTest, ClosePromptFallbacksOnPostCopyPromptsStayIntact)
{
    startGame();
    put(players[1], "Test Shock");
    put(players[1], "Test Color Spirit");
    put(players[1], "Test Watcher");

    Server_Card *landClone = put(players[0], "Test Land Clone", ZoneNames::HAND);
    drag(landClone, ZoneNames::TABLE);
    answer({"Test Shock"});
    ASSERT_NE(game->getPendingResolve(), nullptr);
    cancel(); // cancelling post-Copy Shock enters tapped and fires trigger once
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(landClone->getTapped());
    EXPECT_EQ(zone(players[1], ZoneNames::STACK)->getCards().size(), 1);
    EXPECT_FALSE(noticesOf(0, Event_GameLogNotice::ENTERED_TAPPED).isEmpty());

    // Undo reverts both the copy and the tap recorded by finishEntry/applyNonInteractive.
    undo();
    EXPECT_TRUE(landClone->getCopyOf().isEmpty());
    EXPECT_FALSE(landClone->getTapped());
    EXPECT_TRUE(zone(players[1], ZoneNames::STACK)->getCards().isEmpty());

    Server_Card *spiritClone = put(players[0], "Test Clone", ZoneNames::HAND);
    drag(spiritClone, ZoneNames::TABLE);
    answer({"Test Color Spirit"});
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(game->getPendingResolve()->enterChoice);
    letItTimeOut();
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(spiritClone->getChosenColor().isEmpty());
    EXPECT_FALSE(noticesOf(0, Event_GameLogNotice::RESOLVE_REFUSED).isEmpty());
    EXPECT_EQ(zone(players[1], ZoneNames::STACK)->getCards().size(), 1);
}

// Refused Copy/Choice/Devour keeps manualFallback (does not set etbReplacementApplied or refuse twice).
TEST_F(S43EnterPlanTest, RefusedEtbReplacementLogsOnceAndLeavesManual)
{
    startGame();
    // Copy-blocked battlefield: only a prototyped creature (CR 718.3b) exists, so Test Clone refuses once without SBA
    // killing it.
    Server_Card *bear = put(players[1], "Test Bear");
    Server_Card *firstClone = put(players[1], "Test Clone", ZoneNames::HAND);
    drag(firstClone, ZoneNames::TABLE);
    answer({"Test Bear"});
    ASSERT_EQ(game->getPendingResolve(), nullptr);
    firstClone->setPrototyped(true);
    // Remove Test Bear so only the prototyped creature remains on the battlefield.
    CardToMove toGrave;
    toGrave.set_card_id(bear->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[1]->moveCard(ges, zone(players[1], ZoneNames::TABLE), {&toGrave},
                                   zone(players[1], ZoneNames::GRAVE), 0, 0),
              Response::RespOk);

    Server_Card *blockedClone = put(players[0], "Test Clone", ZoneNames::HAND);
    drag(blockedClone, ZoneNames::TABLE);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_FALSE(blockedClone->getEtbReplacementApplied());
    EXPECT_EQ(noticesOf(0, Event_GameLogNotice::RESOLVE_REFUSED).size(), 1);
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().contains(blockedClone));

    // Re-evaluating into a refused Devour after Copy also logs once and keeps etbReplacementApplied false.
    put(players[1], "Test Two Devour");
    Server_Card *devourClone = put(players[0], "Test Clone", ZoneNames::HAND);
    drag(devourClone, ZoneNames::TABLE);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answer({"Test Two Devour"});
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_FALSE(devourClone->getEtbReplacementApplied());
    EXPECT_EQ(noticesOf(0, Event_GameLogNotice::RESOLVE_REFUSED).size(), 2);
}

// Automation off: EnterBatch / EnterPromptQueue leave everything manual with no prompts or automatic changes.
TEST_F(S43EnterPlanTest, AutomationOffLeavesEverythingManual)
{
    startGame(false, false);
    put(players[1], "Test Color Spirit");
    Server_Card *clone = put(players[0], "Test Clone", ZoneNames::HAND);
    drag(clone, ZoneNames::TABLE);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(clone->getCopyOf().isEmpty());

    Server_Card *shock = put(players[0], "Test Shock", ZoneNames::HAND);
    drag(shock, ZoneNames::TABLE);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_FALSE(shock->getTapped());
}

} // namespace
