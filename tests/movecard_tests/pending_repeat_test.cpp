/** @file pending_repeat_test.cpp
 *  @brief Loops that read what an earlier link of the same resolve changes (Soul of Emancipation, Goldwardens' Gambit),
 * and Awaken the Maelstrom. Uses the real card scripts.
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

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

using movecard_test::QuietRng;

using movecard_test::QuietUserInterface;

using movecard_test::ScriptedServer;

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"sword", "Name:Test Sword\nManaCost:1\nTypes:Artifact Equipment\nK:Equip:2\n"},
    {"soul",
     "Name:Soul of Emancipation\nManaCost:4 G W U\nTypes:Creature Avatar\nPT:5/7\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigDestroy | "
     "TriggerDescription$ When CARDNAME enters, destroy up to three other target nonland permanents. For each of "
     "those permanents, its controller creates a 3/3 white Angel creature token with flying.\n"
     "SVar:TrigDestroy:DB$ Destroy | TargetMin$ 0 | TargetMax$ 3 | ValidTgts$ Permanent.nonLand | TgtPrompt$ Choose "
     "up to three nonland permanents | RememberTargets$ True | SubAbility$ MakeTokens\n"
     "SVar:MakeTokens:DB$ RepeatEach | RepeatSubAbility$ DBToken | DefinedCards$ Remembered | UseImprinted$ True | "
     "ChangeZoneTable$ True | SubAbility$ DBCleanup\n"
     "SVar:DBToken:DB$ Token | TokenScript$ w_3_3_angel_flying | TokenOwner$ ImprintedController\n"
     "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    {"brume",
     "Name:Batwing Brume\nManaCost:1 WB\nTypes:Instant\n"
     "A:SP$ Fog | ConditionManaSpent$ W | SubAbility$ BatwingRepeat | SpellDescription$ Prevent all combat damage "
     "that would be dealt this turn if {W} was spent to cast this spell. Each player loses 1 life for each attacking "
     "creature they control if {B} was spent to cast this spell. | StackDescription$ SpellDescription\n"
     "SVar:BatwingRepeat:DB$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ BatwingLoseLife\n"
     "SVar:BatwingLoseLife:DB$ LoseLife | LifeAmount$ X | Defined$ Remembered | ConditionManaSpent$ B\n"
     "SVar:X:PlayerCountRemembered$Valid Creature.YouCtrl+attacking\n"},
    {"awaken", "Name:Awaken the Maelstrom\nManaCost:no cost\nTypes:Sorcery\n"
               "A:SP$ Draw | NumCards$ 2 | ValidTgts$ Player | SubAbility$ DBChangeZone | SpellDescription$ Target "
               "player draws two cards.\n"
               "SVar:DBChangeZone:DB$ ChangeZone | Origin$ Hand | Destination$ Battlefield | SubAbility$ DBCopy | "
               "ChangeType$ Artifact | ChangeNum$ 1\n"
               "SVar:DBCopy:DB$ CopyPermanent | Choices$ Permanent.YouCtrl | ChoiceTitle$ Choose a permanent you "
               "control to copy | SubAbility$ DBCounter\n"
               "SVar:DBCounter:DB$ PutCounter | Choices$ Creature.YouCtrl | ChoiceTitle$ Choose one, two, or three "
               "creatures you control to distribute counters to | CounterType$ P1P1 | CounterNum$ 3 | ChoiceAmount$ 3 "
               "| MinChoiceAmount$ 1 | DividedAsYouChoose$ 3 | SubAbility$ DBDestroy\n"
               "SVar:DBDestroy:DB$ Destroy | ValidTgts$ Permanent.OppCtrl | TgtPrompt$ Select target permanent an "
               "opponent controls to destroy\n"},
    {"gambit",
     "Name:Goldwardens' Gambit\nManaCost:6 R R\nTypes:Sorcery\nK:Affinity:Equipment\n"
     "A:SP$ Token | TokenScript$ r_2_2_rebel | TokenOwner$ You | RememberTokens$ True | TokenAmount$ 5 | "
     "SubAbility$ DBRepeat | PumpKeywords$ Haste | PumpDuration$ EOT | SpellDescription$ Create five 2/2 red Rebel "
     "creature tokens. They gain haste until end of turn. For each of those tokens, you may attach an Equipment you "
     "control to it.\n"
     "SVar:DBRepeat:DB$ RepeatEach | UseImprinted$ True | DefinedCards$ DirectRemembered | RepeatSubAbility$ "
     "DBAttach | SubAbility$ DBCleanup\n"
     "SVar:DBAttach:DB$ Attach | Choices$ Equipment.YouCtrl+!IsRemembered | Defined$ Imprinted | RememberAttached$ "
     "True | ChoiceTitle$ Choose an equipment to attach to this token | Optional$ True\n"
     "SVar:DBCleanup:DB$ Cleanup | ClearImprinted$ True | ClearRemembered$ True\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Test Bear", "main");
        deck.addCard("Test Sword", "main");
        deck.addCard("Awaken the Maelstrom", "main");
        deck.addCard("Soul of Emancipation", "main");
        deck.addCard("Batwing Brume", "main");
        deck.addCard("Goldwardens' Gambit", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class PendingRepeatTest : public ::testing::Test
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
        server.library.addTokenScript(
            "w_3_3_angel_flying",
            "Name:Angel Token\nManaCost:no cost\nTypes:Creature Angel\nPT:3/3\nK:Flying\nOracle:\n");
        server.library.addTokenScript(
            "r_2_2_rebel", "Name:Rebel Token\nManaCost:no cost\nColors:red\nTypes:Creature Rebel\nPT:2/2\nOracle:\n");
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

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    /// Moves a card from hand to the battlefield by a client command, so its enters trigger fires.
    Server_Card *enter(Server_Player *player, const QString &name)
    {
        Server_Card *card = nullptr;
        for (Server_Card *c : zone(player, ZoneNames::HAND)->getCards()) {
            if (c->getName() == name) {
                card = c;
                break;
            }
        }
        if (!card) {
            card = put(player, name, ZoneNames::HAND);
        }
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_x(0);
        cmd->set_y(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        return zone(player, ZoneNames::TABLE)->getCard(card->getId());
    }

    static Server_Card *offerOn(Server_Player *player)
    {
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                return card;
            }
        }
        return nullptr;
    }

    static int angels(Server_Player *player)
    {
        int n = 0;
        for (const Server_Card *card : zone(player, ZoneNames::TABLE)->getCards()) {
            n += card->getTokenScript() == QLatin1String("w_3_3_angel_flying") ? 1 : 0;
        }
        return n;
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, const Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }
};

TEST_F(PendingRepeatTest, SoulOfEmancipationGivesEachDestroyedPermanentsControllerAnAngel)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Bear");
    Server_Card *theirs = put(players[1], "Test Bear");
    Server_Card *soul = enter(players[0], "Soul of Emancipation");
    ASSERT_NE(soul, nullptr);
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    ASSERT_EQ(arrow(players[0], offer, mine), Response::RespOk);
    ASSERT_EQ(arrow(players[0], offer, theirs), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offer, ges), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 1);
    EXPECT_EQ(zone(players[1], ZoneNames::GRAVE)->getCards().size(), 1);
    EXPECT_EQ(angels(players[0]), 1);
    EXPECT_EQ(angels(players[1]), 1);
    EXPECT_EQ(angels(players[2]), 0);
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(angels(players[0]), 0);
    EXPECT_EQ(angels(players[1]), 0);
    EXPECT_EQ(zone(players[1], ZoneNames::GRAVE)->getCards().size(), 0);
}

TEST_F(PendingRepeatTest, BatwingBrumeCostsEachPlayerOneLifePerAttackerWhenBlackWasSpent)
{
    startGame();
    for (Server_Player *p : {players[0], players[0], players[1]}) {
        Server_Card *bear = put(p, "Test Bear");
        ASSERT_NE(bear, nullptr);
        bear->setAttacking(true);
    }
    Server_Card *spell = put(players[0], "Batwing Brume", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    spell->setManaSpent(QList<int>{1, 0, 1, 0, 0, 0}); // W and B
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 38);
    EXPECT_EQ(players[1]->getLifeTotal(), 39);
    EXPECT_EQ(players[2]->getLifeTotal(), 40);
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
}

TEST_F(PendingRepeatTest, GoldwardensGambitMakesFiveRebelsAndLeavesAnUnchosenEquipmentUnattached)
{
    startGame();
    Server_Card *sword = put(players[0], "Test Sword");
    Server_Card *gambit = put(players[0], "Goldwardens' Gambit", ZoneNames::STACK);
    ASSERT_NE(gambit, nullptr);
    GameEventStorage ges;
    const Response::ResponseCode code = resolve(players[0], gambit, ges);
    ASSERT_EQ(code, Response::RespOk);
    int rebels = 0;
    for (const Server_Card *card : zone(players[0], ZoneNames::TABLE)->getCards()) {
        rebels += card->getTokenScript() == QLatin1String("r_2_2_rebel") ? 1 : 0;
    }
    EXPECT_EQ(rebels, 5);
    EXPECT_EQ(sword->getParentCard(), nullptr);
}

TEST_F(PendingRepeatTest, GoldwardensGambitAttachesEachChosenEquipmentToADifferentToken)
{
    // CR 701.3b / 608.2c: each token is asked in turn; an Equipment already attached this resolve is not offered again.
    startGame();
    Server_Card *swordA = put(players[0], "Test Sword");
    Server_Card *swordB = put(players[0], "Test Sword");
    Server_Card *gambit = put(players[0], "Goldwardens' Gambit", ZoneNames::STACK);
    ASSERT_NE(gambit, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], gambit, ges), Response::RespOk);
    int answered = 0;
    QStringList seen;
    while (game->getPendingResolve() != nullptr && answered < 12) {
        const auto *pending = game->getPendingResolve();
        seen << QString::number(int(pending->spec.kind)) + ":" + QString::number(pending->spec.options.size());
        GameEventStorage answerGes;
        Command_PromptResponse cmd;
        cmd.set_prompt_id(pending->promptId);
        cmd.add_option(0);
        ResponseContainer rc(0);
        ASSERT_EQ(players[0]->cmdPromptResponse(cmd, rc, answerGes), Response::RespOk) << seen.join(' ').toStdString();
        ++answered;
    }
    int rebels = 0;
    for (const Server_Card *card : zone(players[0], ZoneNames::TABLE)->getCards()) {
        rebels += card->getTokenScript() == QLatin1String("r_2_2_rebel") ? 1 : 0;
    }
    EXPECT_EQ(rebels, 5);
    ASSERT_NE(swordA->getParentCard(), nullptr);
    ASSERT_NE(swordB->getParentCard(), nullptr);
    EXPECT_NE(swordA->getParentCard(), swordB->getParentCard());
    EXPECT_EQ(swordA->getParentCard()->getTokenScript(), QLatin1String("r_2_2_rebel"));
    EXPECT_EQ(swordB->getParentCard()->getTokenScript(), QLatin1String("r_2_2_rebel"));
}

TEST_F(PendingRepeatTest, AwakenTheMaelstromResolvesItsDrawCopyCountersAndDestroy)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Bear");
    Server_Card *theirs = put(players[1], "Test Bear");
    Server_Card *spell = put(players[0], "Awaken the Maelstrom", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(0);
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(0);
        ResponseContainer rc(0);
        GameEventStorage arrowGes;
        ASSERT_EQ(players[0]->cmdCreateArrow(cmd, rc, arrowGes), Response::RespOk);
    }
    ASSERT_EQ(arrow(players[0], spell, theirs), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    int answered = 0;
    QStringList seen;
    while (game->getPendingResolve() != nullptr && answered < 12) {
        const auto *pending = game->getPendingResolve();
        seen << QString::number(int(pending->spec.kind)) + ":" + QString::number(pending->spec.options.size());
        GameEventStorage answerGes;
        Command_PromptResponse cmd;
        cmd.set_prompt_id(pending->promptId);
        cmd.add_option(0);
        if (pending->spec.kind == PromptSpec::Divide) {
            cmd.add_amount(3);
        }
        ResponseContainer rc(0);
        ASSERT_EQ(players[0]->cmdPromptResponse(cmd, rc, answerGes), Response::RespOk) << seen.join(' ').toStdString();
        ++answered;
    }
    EXPECT_EQ(zone(players[1], ZoneNames::GRAVE)->getCards().size(), 1);
    EXPECT_EQ(mine->getCounter(mine->counterIdForType(QStringLiteral("P1P1"))), 3) << seen.join(' ').toStdString();
    // the bear, an artifact put in from hand, and a token copy of the bear
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 3);
}

} // namespace
