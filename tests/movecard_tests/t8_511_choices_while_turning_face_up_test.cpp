/** @file t8_511_choices_while_turning_face_up_test.cpp
 *  @brief Choices asked while a permanent is turned face up. `Event$ TurnFaceUp | ValidCard$ Card.Self`
 *         replacements whose body asks something are read and applied in both flip paths: a morph form choice
 *         (Aquamorph Entity), an Aura attaching itself (Gift of Doom) and a copy that lasts until the card is turned
 *         face down (Vesuvan Shapeshifter). Scripts are made-up cards.
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_eval_cache.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_turn_service.h"
#include "movecard_test_fixture.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{

using movecard_test::LowestRng;

using movecard_test::QuietUserInterface;

using movecard_test::ScriptedServer;

const char *kScripts[][2] = {
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"plains", "Name:Plains\nTypes:Basic Land Plains\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"giant", "Name:Test Giant\nManaCost:2 G\nTypes:Creature Giant\nPT:3/3\n"},
    // Aquamorph Entity: as it turns up, it becomes the controller's choice of 5/1 or 1/5.
    {"morphchoice",
     "Name:Test Morph Choice\nManaCost:1 G\nTypes:Creature Shapeshifter\nPT:*/*\nK:Morph:1 G\n"
     "R:Event$ TurnFaceUp | ValidCard$ Card.Self | ActiveZones$ Battlefield | Layer$ Copy | Secondary$ True | "
     "ReplaceWith$ MorphChoice | Description$ As CARDNAME is turned face up, it becomes your choice of 5/1 or 1/5.\n"
     "SVar:MorphChoice:DB$ GenericChoice | Defined$ You | Choices$ BigTough,BigPower\n"
     "SVar:BigPower:DB$ Clone | Defined$ Self | SetPower$ 5 | SetToughness$ 1 | SpellDescription$ CARDNAME is 5/1\n"
     "SVar:BigTough:DB$ Clone | Defined$ Self | SetPower$ 1 | SetToughness$ 5 | SpellDescription$ CARDNAME is 1/5\n"},
    // Gift of Doom: as it turns up, it may attach to a creature.
    {"morphattach", "Name:Test Morph Attach\nManaCost:2 B\nTypes:Enchantment Aura\nK:Enchant:Creature\nK:Morph:1 B\n"
                    "R:Event$ TurnFaceUp | ValidCard$ Card.Self | ReplaceWith$ DBAttach | ActiveZones$ Battlefield | "
                    "Description$ As CARDNAME is turned face up, you may attach it to a creature.\n"
                    "SVar:DBAttach:DB$ Attach | Choices$ Creature | ChoiceTitle$ Choose a creature | Object$ Self | "
                    "Optional$ True | AILogic$ Pump\n"},
    // Vesuvan Shapeshifter: as it turns up, it may copy another creature until it is turned face down.
    {"morphcopy",
     "Name:Test Morph Copy\nManaCost:3 U\nTypes:Creature Shapeshifter\nPT:0/0\nK:Morph:1 U\n"
     "R:Event$ TurnFaceUp | ValidCard$ Card.Self | Optional$ True | ReplaceWith$ DBCopy | "
     "ActiveZones$ Battlefield | Secondary$ True | ReplacementResult$ Updated | Description$ As CARDNAME is "
     "turned face up, you may choose another creature on the battlefield. If you do, until CARDNAME is turned face "
     "down, it becomes a copy of that creature.\n"
     "SVar:DBCopy:DB$ Clone | Choices$ Creature.Other | AddTriggers$ VesShapeUpkeepTrig | "
     "AddSVars$ VesShapeTurn,VesShapeUpkeepTrig | Duration$ UntilFacedown\n"
     "SVar:VesShapeUpkeepTrig:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield | "
     "Execute$ VesShapeTurn | OptionalDecider$ You | TriggerDescription$ At the beginning of your upkeep, you may "
     "turn CARDNAME face down.\n"
     "SVar:VesShapeTurn:DB$ SetState | Defined$ Self | Mode$ TurnFaceDown\n"},
    // A watcher: its trigger must be offered only once the turn-up (and its choice) has happened.
    {"upwatcher", "Name:Test Up Watcher\nManaCost:1 U\nTypes:Creature Wizard\nPT:1/1\n"
                  "T:Mode$ TurnFaceUp | ValidCard$ Permanent | Execute$ TrigGain | TriggerZones$ Battlefield | "
                  "TriggerDescription$ whenever a permanent is turned face up, you gain 1 life.\n"
                  "SVar:TrigGain:DB$ GainLife | LifeAmount$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Bear", "Test Giant", "Test Morph Choice", "Test Morph Attach", "Test Morph Copy", "Test Up Watcher"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Plains", "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class TurnUpChoicesTest : public ::testing::Test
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
        // The board cache is keyed on more than the active player, and these tests switch turns by hand.
        serverrules::setEvalCacheEnabledForTest(false);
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
        serverrules::setEvalCacheEnabledForTest(true);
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
        keepAllOpeningHands(game);
        game->turn().setActivePhase(3); // first main phase, so the special action is allowed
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

    /// Moves @p card between the sender's zones as a client's Command_MoveCard does, face down when asked.
    static Response::ResponseCode
    moveByCommand(Server_Player *p, Server_Card *card, const char *from, const char *to, bool faceDown)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(p->getPlayerId());
        cmd->set_start_zone(from);
        auto *moved = cmd->mutable_cards_to_move()->add_card();
        moved->set_card_id(card->getId());
        moved->set_face_down(faceDown);
        cmd->set_target_player_id(p->getPlayerId());
        cmd->set_target_zone(to);
        cmd->set_x(qstrcmp(to, ZoneNames::STACK) == 0 ? -1 : 0);
        cmd->set_y(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        return p->processGameCommand(command, rc, ges);
    }

    /// Sends Command_FlipCard face up for @p card on the sender's battlefield, paying its cost when @p payCost is set.
    static Response::ResponseCode
    turnFaceUp(Server_Player *p, Server_Card *card, bool payCost, QStringList *said = nullptr)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_FlipCard::ext);
        cmd->set_zone(ZoneNames::TABLE);
        cmd->set_card_id(card->getId());
        cmd->set_face_down(false);
        cmd->set_pay_cost(payCost);
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode code = p->processGameCommand(command, rc, ges);
        if (said) {
            for (const auto *item : ges.getGameEventList()) {
                if (item->getGameEvent().HasExtension(Event_GameLogNotice::ext)) {
                    said->append(
                        QString::fromStdString(item->getGameEvent().GetExtension(Event_GameLogNotice::ext).reason()));
                }
            }
        }
        return code;
    }

    /// Sends Command_FlipCard face down for @p card on the sender's battlefield.
    static Response::ResponseCode turnFaceDown(Server_Player *p, Server_Card *card)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_FlipCard::ext);
        cmd->set_zone(ZoneNames::TABLE);
        cmd->set_card_id(card->getId());
        cmd->set_face_down(true);
        ResponseContainer rc(0);
        GameEventStorage ges;
        return p->processGameCommand(command, rc, ges);
    }

    /// Answers the open prompt with option @p index, or cancels it when negative.
    void answer(Server_Player *player, int index)
    {
        const PendingResolve *prompt = game->getPendingResolve();
        ASSERT_NE(prompt, nullptr);
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_PromptResponse::ext);
        cmd->set_prompt_id(prompt->promptId);
        if (index < 0) {
            cmd->set_cancel(true);
        } else {
            cmd->add_option(index);
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
    }

    static Response::ResponseCode undoMana(Server_Player *p)
    {
        Command_UndoMana cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return p->cmdUndoMana(cmd, rc, ges);
    }

    /// The offered triggers waiting on @p player's stack.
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

    static Server_Counter *counter(Server_Player *player, const QString &name)
    {
        for (Server_Counter *c : player->getCounters()) {
            if (c->getName() == name) {
                return c;
            }
        }
        return nullptr;
    }

    static void setPool(Server_Player *player, const QString &name, int value)
    {
        Server_Counter *c = counter(player, name);
        ASSERT_NE(c, nullptr);
        ASSERT_TRUE(c->setCount(value) || c->getCount() == value);
    }
};

#define NEED_MORPH_ONTO_TABLE(card, name, p)                                                                           \
    Server_Card *card = put(p, name, ZoneNames::HAND);                                                                 \
    ASSERT_NE(card, nullptr);                                                                                          \
    ASSERT_EQ(moveByCommand(p, card, ZoneNames::HAND, ZoneNames::STACK, true), Response::RespOk);                      \
    ASSERT_EQ(moveByCommand(p, card, ZoneNames::STACK, ZoneNames::TABLE, true), Response::RespOk);                     \
    ASSERT_TRUE(card->getFaceDown())

} // namespace

// The three bodies are read: a branch choice, an attach and a copy that ends when turned face down.
TEST_F(TurnUpChoicesTest, TargetBodiesAreRead)
{
    const auto replacementOf = [&](const char *name) {
        const auto script = server.library.find(QString::fromLatin1(name)).script;
        EXPECT_NE(script, nullptr);
        rules::ReplacementSpec found;
        for (const rules::ScriptAbility &line : script->faces[0].replacements) {
            const rules::ReplacementSpec spec = rules::ReplacementSpec::parse(script->faces[0], line);
            if (spec.kind != rules::ReplacementSpec::Unsupported) {
                found = spec;
            }
        }
        return found;
    };
    const rules::ReplacementSpec branch = replacementOf("Test Morph Choice");
    EXPECT_EQ(branch.kind, rules::ReplacementSpec::TurnFaceUpPromptLine);
    EXPECT_EQ(branch.turnFaceUpPrompt().kind, rules::ReplacementSpec::TurnFaceUpPrompt::Kind::Branch);
    EXPECT_EQ(branch.turnFaceUpPrompt().branches, (QStringList{"BigTough", "BigPower"}));
    const rules::ReplacementSpec attach = replacementOf("Test Morph Attach");
    EXPECT_EQ(attach.kind, rules::ReplacementSpec::TurnFaceUpPromptLine);
    EXPECT_EQ(attach.turnFaceUpPrompt().kind, rules::ReplacementSpec::TurnFaceUpPrompt::Kind::Attach);
    EXPECT_TRUE(attach.turnFaceUpPrompt().optional);
    const rules::ReplacementSpec clone = replacementOf("Test Morph Copy");
    EXPECT_EQ(clone.kind, rules::ReplacementSpec::TurnFaceUpPromptLine);
    EXPECT_EQ(clone.turnFaceUpPrompt().kind, rules::ReplacementSpec::TurnFaceUpPrompt::Kind::Clone);
    EXPECT_TRUE(clone.turnFaceUpPrompt().optional);
    EXPECT_EQ(clone.turnFaceUpPrompt().clone.duration, rules::CopySpec::Duration::UntilFaceDown);
}

// The plain flip path asks which form the permanent becomes, and applies it.
TEST_F(TurnUpChoicesTest, PlainFlipAsksTheBranchChoice)
{
    startGame();
    Server_Player *p = players[0];
    NEED_MORPH_ONTO_TABLE(card, "Test Morph Choice", p);
    ASSERT_EQ(turnFaceUp(p, card, false), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr) << "a question is asked before anything is applied";
    answer(p, 1); // BigPower
    EXPECT_FALSE(card->getFaceDown());
    EXPECT_EQ(card->getPT(), QStringLiteral("5/1"));
}

// The paid flip path (the morph special action) asks the same question, and the mana undo takes the whole turn-up
// back as one unit.
TEST_F(TurnUpChoicesTest, PaidFlipAsksTheBranchChoiceAndUndoIsOneUnit)
{
    startGame();
    Server_Player *p = players[0];
    NEED_MORPH_ONTO_TABLE(card, "Test Morph Choice", p);
    game->turn().setActivePlayer(p->getPlayerId());
    setPool(p, "g", 1);
    setPool(p, "x", 1);
    QStringList said;
    ASSERT_EQ(turnFaceUp(p, card, true, &said), Response::RespOk) << said.join("; ").toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answer(p, 0); // BigTough
    EXPECT_FALSE(card->getFaceDown());
    EXPECT_EQ(card->getPT(), QStringLiteral("1/5"));
    ASSERT_EQ(undoMana(p), Response::RespOk);
    EXPECT_TRUE(card->getFaceDown());
}

// The attach answer attaches the Aura that just turned up.
TEST_F(TurnUpChoicesTest, TurnUpAttachesTheAura)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *host = put(p, "Test Bear");
    ASSERT_NE(host, nullptr);
    NEED_MORPH_ONTO_TABLE(aura, "Test Morph Attach", p);
    ASSERT_EQ(turnFaceUp(p, aura, false), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answer(p, 0);
    EXPECT_EQ(aura->getParentCard(), host);
}

// Declining the attach still turns the Aura up (and the state checks then put it into the graveyard as an
// unattached Aura).
TEST_F(TurnUpChoicesTest, DeclinedAttachStillTurnsUp)
{
    startGame();
    Server_Player *p = players[0];
    ASSERT_NE(put(p, "Test Bear"), nullptr);
    NEED_MORPH_ONTO_TABLE(aura, "Test Morph Attach", p);
    ASSERT_EQ(turnFaceUp(p, aura, false), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answer(p, -1);
    EXPECT_FALSE(aura->getFaceDown());
    EXPECT_EQ(aura->getParentCard(), nullptr);
}

// No creature to attach to: nothing is asked, the Aura still turns up (and the state checks then put it into the
// graveyard as an unattached Aura).
TEST_F(TurnUpChoicesTest, NoLegalHostAsksNothing)
{
    startGame();
    Server_Player *p = players[0];
    NEED_MORPH_ONTO_TABLE(aura, "Test Morph Attach", p);
    ASSERT_EQ(turnFaceUp(p, aura, false), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_FALSE(aura->getFaceDown());
}

// The TurnFaceUp event is offered only after the choice is answered, so its triggers see what the permanent became.
TEST_F(TurnUpChoicesTest, TurnUpTriggerIsOfferedAfterTheChoice)
{
    startGame();
    Server_Player *p = players[0];
    ASSERT_NE(put(p, "Test Up Watcher"), nullptr);
    NEED_MORPH_ONTO_TABLE(card, "Test Morph Choice", p);
    ASSERT_EQ(turnFaceUp(p, card, false), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(offers(p).isEmpty()) << "the choice is answered first";
    answer(p, 0);
    EXPECT_EQ(offers(p).size(), 1) << "the TurnFaceUp event is offered once the answer is settled";
}

// The copy is applied, and it ends when the permanent is turned face down.
TEST_F(TurnUpChoicesTest, TurnUpCopyEndsWhenTurnedFaceDown)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *giant = put(p, "Test Giant");
    ASSERT_NE(giant, nullptr);
    NEED_MORPH_ONTO_TABLE(card, "Test Morph Copy", p);
    ASSERT_EQ(turnFaceUp(p, card, false), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answer(p, 0);
    EXPECT_EQ(card->getCopyOf(), QStringLiteral("Test Giant"));
    EXPECT_EQ(card->getPT(), QStringLiteral("3/3"));
    serverrules::DurationMoment endOfTurn;
    endOfTurn.kind = serverrules::DurationMoment::TurnEnd;
    endOfTurn.activePlayer = game->turn().getActivePlayer();
    GameEventStorage turnGes;
    game->sweepDurations(endOfTurn, turnGes);
    EXPECT_EQ(card->getCopyOf(), QStringLiteral("Test Giant")) << "the copy lasts past the end of the turn";
    ASSERT_EQ(turnFaceDown(p, card), Response::RespOk);
    EXPECT_TRUE(card->getCopyOf().isEmpty()) << "the copy ends when it is turned face down";
}

// CR 707.2: a token copy with exceptions is copied with them, and they end with the copy.
TEST_F(TurnUpChoicesTest, TurnUpCopyOfATokenCopyTakesItsExceptions)
{
    startGame();
    Server_Player *p = players[0];
    GameEventStorage ges;
    Server_Card *token = p->createTokenCard(p->getZones().value(ZoneNames::TABLE), {"Test Giant", QString()}, 0, 0,
                                            QString(), true, ges, false, QString(), "2/2");
    ASSERT_NE(token, nullptr);
    CardRulesState::CopyMods mods;
    mods.addTypes = QStringList{"Zombie"};
    mods.setsPower = mods.setsToughness = true;
    mods.power = mods.toughness = 2;
    token->setCopyOf("Test Giant");
    token->setCopyMods(mods);
    NEED_MORPH_ONTO_TABLE(card, "Test Morph Copy", p);
    ASSERT_EQ(turnFaceUp(p, card, false), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answer(p, 0);
    EXPECT_EQ(card->getCopyOf(), QStringLiteral("Test Giant"));
    EXPECT_EQ(card->getCopyMods().addTypes, QStringList{"Zombie"});
    EXPECT_EQ(card->getPT(), QStringLiteral("2/2"));
    ASSERT_EQ(turnFaceDown(p, card), Response::RespOk);
    EXPECT_TRUE(card->getCopyOf().isEmpty());
    EXPECT_TRUE(card->getCopyMods().isEmpty());
}

// What the server can't copy is said to be left out, without naming it; with nothing else to copy, a notice says so.
TEST_F(TurnUpChoicesTest, TurnUpCopySaysWhatIsLeftOut)
{
    for (const bool another : {true, false}) {
        SCOPED_TRACE(another ? "one can be copied" : "none can be copied");
        startGame();
        Server_Player *p = players[0];
        Server_Card *giant = put(p, "Test Giant");
        ASSERT_NE(giant, nullptr);
        giant->setCastMode(CastMode::Prototype);
        if (another) {
            ASSERT_NE(put(p, "Test Bear"), nullptr);
        }
        NEED_MORPH_ONTO_TABLE(card, "Test Morph Copy", p);
        QStringList said;
        ASSERT_EQ(turnFaceUp(p, card, false, &said), Response::RespOk);
        const PendingResolve *pending = game->getPendingResolve();
        if (another) {
            ASSERT_NE(pending, nullptr);
            EXPECT_EQ(pending->spec.options.size(), 1);
            EXPECT_TRUE(pending->spec.text.contains("is not listed"));
            EXPECT_FALSE(pending->spec.text.contains("Giant"));
        } else {
            EXPECT_EQ(pending, nullptr);
            EXPECT_TRUE(said.join("; ").contains("can't copy")) << said.join("; ").toStdString();
        }
        delete game;
        game = nullptr;
    }
}
