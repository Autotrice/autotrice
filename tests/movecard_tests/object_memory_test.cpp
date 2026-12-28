/** @file object_memory_test.cpp
 *  @brief F3-1: memory-object-ref: F3-1: memory-object-ref
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_phasing.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/flow_spec.h>
#include <libcockatrice/rules/memory_spec.h>
#include <libcockatrice/rules/script_support.h>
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

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    // F3-4: ability 0 remembers the card it draws, ability 1 reads it.
    {"keeper", "Name:Test Keeper\nManaCost:1\nTypes:Creature Bear\nPT:1/1\n"
               "A:AB$ Draw | Cost$ 0 | NumCards$ 1 | RememberDrawn$ True\n"
               "A:AB$ GainLife | Cost$ 0 | LifeAmount$ X\n"
               "SVar:X:Remembered$Amount\n"},
    // F3-4: remembers and clears it within one chain; a second ability reads it.
    {"sweeper", "Name:Test Sweeper\nManaCost:1\nTypes:Creature Bear\nPT:1/1\n"
                "A:AB$ Draw | Cost$ 0 | NumCards$ 1 | RememberDrawn$ True | SubAbility$ DBClean\n"
                "SVar:DBClean:DB$ Cleanup | ClearRemembered$ True\n"
                "A:AB$ Draw | Cost$ 0 | NumCards$ 1 | Defined$ Remembered\n"},
    // F3-4: ability 0 draws and remembers; ability 1 remembers too but a random discard (not served after a remembered
    // draw) refuses it.
    {"refuser", "Name:Test Refuser\nManaCost:1\nTypes:Creature Bear\nPT:1/1\n"
                "A:AB$ Draw | Cost$ 0 | NumCards$ 1 | RememberDrawn$ True\n"
                "A:AB$ Draw | Cost$ 0 | NumCards$ 1 | RememberDrawn$ True | SubAbility$ DBDiscard\n"
                "SVar:DBDiscard:DB$ Discard | Defined$ You | NumCards$ 1 | Mode$ Random\n"
                "A:AB$ GainLife | Cost$ 0 | LifeAmount$ X\n"
                "SVar:X:Remembered$Amount\n"},
    // F3-4: remembers, but nothing else reads it: the permanent keeps nothing.
    {"loner", "Name:Test Loner\nManaCost:1\nTypes:Creature Bear\nPT:1/1\n"
              "A:AB$ Draw | Cost$ 0 | NumCards$ 1 | RememberDrawn$ True | SubAbility$ DBRead\n"
              "SVar:DBRead:DB$ GainLife | LifeAmount$ X\n"
              "SVar:X:Remembered$Amount\n"},
    // F3-4: ability 0 makes a token and remembers it; ability 1 reads it.
    {"tokener", "Name:Test Tokener\nManaCost:1\nTypes:Creature Bear\nPT:1/1\n"
                "A:AB$ Token | Cost$ 0 | TokenScript$ w_1_1_test | RememberTokens$ True\n"
                "A:AB$ GainLife | Cost$ 0 | LifeAmount$ X\n"
                "SVar:X:Remembered$Amount\n"},
    // F3-4: ability 0 offers a reflexive trigger whose chain remembers; ability 1 reads it.
    {"reflexer", "Name:Test Reflexer\nManaCost:1\nTypes:Creature Bear\nPT:1/1\n"
                 "A:AB$ ImmediateTrigger | Cost$ 0 | Execute$ TrigRem\n"
                 "SVar:TrigRem:DB$ Draw | NumCards$ 1 | RememberDrawn$ True\n"
                 "SVar:TrigBad:DB$ NotAnApiAtAll | RememberDrawn$ True\n"
                 "A:AB$ GainLife | Cost$ 0 | LifeAmount$ X\n"
                 "SVar:X:Remembered$Amount\n"},
};

// F3-5: ability 0 remembers the card it draws; ability 1 or 2 reads it back.
const char *kReadScripts[][2] = {
    {"warden", "Name:Test Warden\nManaCost:1\nTypes:Creature Bear\nPT:1/1\n"
               "A:AB$ Token | Cost$ 0 | TokenScript$ w_1_1_test | RememberTokens$ True\n"
               "A:AB$ Tap | Cost$ 0 | Defined$ Remembered\n"},
    {"gater", "Name:Test Gater\nManaCost:1\nTypes:Creature Bear\nPT:1/1\n"
              "A:AB$ Draw | Cost$ 0 | NumCards$ 1 | RememberDrawn$ True\n"
              "A:AB$ GainLife | Cost$ 0 | LifeAmount$ 3 | ConditionDefined$ Remembered | ConditionPresent$ Card\n"},
    // the writer is manual (a discard the server cannot choose), so the reader is manual too
    {"mixer", "Name:Test Mixer\nManaCost:1\nTypes:Creature Bear\nPT:1/1\n"
              "A:AB$ Draw | Cost$ 0 | NumCards$ 1 | RememberDrawn$ True | SubAbility$ DBDiscard\n"
              "SVar:DBDiscard:DB$ Discard | Defined$ You | NumCards$ 1 | Mode$ Random\n"
              "A:AB$ GainLife | Cost$ 0 | LifeAmount$ 3 | ConditionDefined$ Remembered | ConditionPresent$ Card\n"},
    // ability 1 moves the card ability 0 drew from the hand to the graveyard
    {"binner", "Name:Test Binner\nManaCost:1\nTypes:Creature Bear\nPT:1/1\n"
               "A:AB$ Draw | Cost$ 0 | NumCards$ 1 | RememberDrawn$ True\n"
               "A:AB$ ChangeZone | Cost$ 0 | Defined$ Remembered | Origin$ Hand | Destination$ Graveyard\n"},
    // ability 1 sends the token ability 0 made back to hand (it ceases to exist)
    {"recaller", "Name:Test Recaller\nManaCost:1\nTypes:Creature Bear\nPT:1/1\n"
                 "A:AB$ Token | Cost$ 0 | TokenScript$ w_1_1_test | RememberTokens$ True\n"
                 "A:AB$ ChangeZone | Cost$ 0 | Defined$ Remembered | Origin$ Battlefield | Destination$ Hand\n"},
    // ability 1 offers a reflexive trigger when something is still remembered
    {"echoer", "Name:Test Echoer\nManaCost:1\nTypes:Creature Bear\nPT:1/1\n"
               "A:AB$ Draw | Cost$ 0 | NumCards$ 1 | RememberDrawn$ True\n"
               "A:AB$ ImmediateTrigger | Cost$ 0 | ConditionDefined$ Remembered | ConditionPresent$ Card | "
               "Execute$ DBGain\n"
               "SVar:DBGain:DB$ GainLife | LifeAmount$ 2\n"},
    // nothing on the face remembers
    {"reader", "Name:Test Reader\nManaCost:1\nTypes:Creature Bear\nPT:1/1\n"
               "A:AB$ GainLife | Cost$ 0 | LifeAmount$ 3 | ConditionDefined$ Remembered | ConditionPresent$ Card\n"},
    // F3-6: ability 0 remembers the token it makes; the leaves-the-battlefield trigger taps it
    {"leaver", "Name:Test Leaver\nManaCost:1\nTypes:Creature Bear\nPT:1/1\n"
               "A:AB$ Token | Cost$ 0 | TokenScript$ w_1_1_test | RememberTokens$ True\n"
               "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Any | ValidCard$ Card.Self | "
               "Execute$ TrigBin | TriggerDescription$ When it leaves.\n"
               "SVar:TrigBin:DB$ Tap | Defined$ Remembered\n"},
    // F3-6: the leaves-the-battlefield trigger moves the card imprinted on it
    {"imprinter", "Name:Test Imprinter\nManaCost:1\nTypes:Creature Bear\nPT:1/1\n"
                  "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Any | ValidCard$ Card.Self | "
                  "Execute$ TrigBin | TriggerDescription$ When it leaves.\n"
                  "SVar:TrigBin:DB$ ChangeZone | Defined$ Imprinted | Origin$ Exile | Destination$ Graveyard\n"},
    // F3-11: ConditionDefined$ RememberedLKI reads the remembered cards like Remembered
    {"lkigater", "Name:Test LkiGater\nManaCost:1\nTypes:Creature Bear\nPT:1/1\n"
                 "A:AB$ Draw | Cost$ 0 | NumCards$ 1 | RememberDrawn$ True\n"
                 "A:AB$ GainLife | Cost$ 0 | LifeAmount$ 3 | ConditionDefined$ RememberedLKI | ConditionPresent$ Card\n"
                 "A:AB$ GainLife | Cost$ 0 | LifeAmount$ 3 | ConditionDefined$ RememberedLKI | "
                 "ConditionPresent$ Land\n"
                 "A:AB$ GainLife | Cost$ 0 | LifeAmount$ 3 | ConditionDefined$ RememberedLKI | "
                 "ConditionPresent$ Card.YouCtrl\n"
                 "A:AB$ ImmediateTrigger | Cost$ 0 | ConditionDefined$ RememberedLKI | ConditionPresent$ Card | "
                 "Execute$ DBGain\n"
                 "SVar:DBGain:DB$ GainLife | LifeAmount$ 2\n"},
    // may draw and remember a card whenever another creature dies (an optional trigger); ability 0 reads the memory
    {"decliner", "Name:Test Decliner\nManaCost:1\nTypes:Creature Bear\nPT:1/1\n"
                 "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | "
                 "ValidCard$ Creature.Other+YouCtrl | TriggerZones$ Battlefield | OptionalDecider$ You | "
                 "Execute$ TrigDraw | TriggerDescription$ When another dies.\n"
                 "SVar:TrigDraw:DB$ Draw | NumCards$ 1 | RememberDrawn$ True\n"
                 "A:AB$ GainLife | Cost$ 0 | LifeAmount$ 3 | ConditionDefined$ Remembered | ConditionPresent$ Card\n"},
    // exiles a card as it enters and remembers it (Living Lore's shape); ability 0 reads it back
    {"lorer", "Name:Test Lorer\nManaCost:1\nTypes:Creature Bear\nPT:1/1\nK:ETBReplacement:Copy:ChooseSpell\n"
              "SVar:ChooseSpell:DB$ ChangeZone | ChangeType$ Instant.YouOwn | ChangeNum$ 1 | Hidden$ True | "
              "Origin$ Graveyard | Destination$ Exile | RememberChanged$ True | Mandatory$ True\n"
              "A:AB$ GainLife | Cost$ 0 | LifeAmount$ 3 | ConditionDefined$ Remembered | ConditionPresent$ Card\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Keeper", "Test Sweeper", "Test Refuser", "Test Loner", "Test Tokener", "Test Reflexer", "Test Warden",
          "Test Gater", "Test Gater", "Test Mixer", "Test Reader", "Test Binner", "Test Recaller", "Test Echoer",
          "Test LkiGater", "Test Leaver", "Test Imprinter"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 26; ++i) {
        deck.addCard("Test Bear", "main");
    }
    deck.addCard("Test Lorer", "main"); // last, so the other tests draw the same cards
    deck.addCard("Test Decliner", "main");
    return deck.writeToString_Native().toStdString();
}

class ObjectMemoryTest : public ::testing::Test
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
        for (const auto &[path, text] : kReadScripts) {
            server.library.addScript(path, text);
        }
        server.library.addTokenScript("w_1_1_test", "Name:Test Token\nManaCost:no cost\nColors:white\n"
                                                    "Types:Creature Cat\nPT:1/1\nOracle:\n");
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

    /// Moves the first card called @p name from player 0's hand or library to the battlefield with the move command, so
    /// what it does as it enters is done. put() only moves the card.
    Server_Card *enterByCommand(const QString &name)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(players[0], from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() != name) {
                    continue;
                }
                Server_Card *card = cards[i];
                GameCommand command;
                auto *cmd = command.MutableExtension(Command_MoveCard::ext);
                cmd->set_start_player_id(players[0]->getPlayerId());
                cmd->set_start_zone(from);
                cmd->set_target_player_id(players[0]->getPlayerId());
                cmd->set_target_zone(ZoneNames::TABLE);
                cmd->set_x(0);
                cmd->set_y(0);
                // the library addresses cards by position
                cmd->mutable_cards_to_move()->add_card()->set_card_id(
                    qstrcmp(from, ZoneNames::DECK) == 0 ? i : card->getId());
                GameEventStorage ges;
                ResponseContainer rc(0);
                EXPECT_EQ(players[0]->processGameCommand(command, rc, ges), Response::RespOk);
                return card;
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

    /// Activates ability @p index of @p source and resolves the token; returns the resolve's code.
    Response::ResponseCode activateAndResolve(Server_Card *source, int index, GameEventStorage &ges)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(source->getId());
        cmd.set_ability_index(index);
        ResponseContainer rc(0);
        const Response::ResponseCode activated = players[0]->cmdActivateAbility(cmd, rc, ges);
        if (activated != Response::RespOk) {
            return activated;
        }
        Server_Card *token = zone(players[0], ZoneNames::STACK)->getCards().last();
        return resolve(players[0], token, ges);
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

    static int life(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }

    static int countIn(Server_Player *player, const char *zoneName, const QString &name)
    {
        int n = 0;
        for (const Server_Card *card : zone(player, zoneName)->getCards()) {
            n += card->getName() == name ? 1 : 0;
        }
        return n;
    }

    int reflexiveTriggers() const
    {
        int n = 0;
        for (const Server_Card *card : zone(players[0], ZoneNames::STACK)->getCards()) {
            n += card->isOfferedTrigger() && card->getOfferedTrigger() == rules::kImmediateTriggerOffer ? 1 : 0;
        }
        return n;
    }

    /// The offered triggers on the stack of player 0, oldest first.
    QList<Server_Card *> offeredTriggers() const
    {
        QList<Server_Card *> out;
        for (Server_Card *card : zone(players[0], ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                out.append(card);
            }
        }
        return out;
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }
};

// Moves @p card to @p to; the card keeps its object only when it stays a plain move (not a token).
static void sendTo(Server_Player *player, Server_Card *card, const char *to)
{
    CardToMove move;
    move.set_card_id(card->getId());
    GameEventStorage ges;
    ASSERT_EQ(player->moveCard(ges, card->getZone(), {&move}, player->getZones().value(to), 0, 0), Response::RespOk);
}

TEST_F(ObjectMemoryTest, ImprintedCardThatStaysIsStillImprinted)
{
    startGame();
    Server_Card *source = put(players[0], "Test Bear");
    Server_Card *kept = put(players[0], "Test Bear", ZoneNames::EXILE);
    ASSERT_NE(kept, nullptr);
    source->setImprintedCards({kept});
    EXPECT_EQ(source->getImprintedCards(), QList<Server_Card *>({kept}));
}

TEST_F(ObjectMemoryTest, ImprintedCardThatLeavesAndReturnsIsANewObject)
{
    startGame();
    Server_Card *source = put(players[0], "Test Bear");
    Server_Card *kept = put(players[0], "Test Bear", ZoneNames::EXILE);
    ASSERT_NE(kept, nullptr);
    source->setImprintedCards({kept});
    const int id = kept->getId();
    sendTo(players[0], kept, ZoneNames::HAND);
    EXPECT_TRUE(source->getImprintedCards().isEmpty());
    Server_Card *back = zone(players[0], ZoneNames::HAND)->getCard(id);
    ASSERT_NE(back, nullptr);
    sendTo(players[0], back, ZoneNames::EXILE);
    EXPECT_TRUE(source->getImprintedCards().isEmpty());
}

TEST_F(ObjectMemoryTest, ChosenCardIsStillReadAfterItMoved)
{
    startGame();
    Server_Card *source = put(players[0], "Test Bear");
    Server_Card *chosen = put(players[0], "Test Bear");
    ASSERT_NE(chosen, nullptr);
    source->setChosenCards({chosen});
    sendTo(players[0], chosen, ZoneNames::GRAVE);
    EXPECT_EQ(source->getChosenCards().size(), 1);
}

TEST_F(ObjectMemoryTest, ImprintEffectThenResetAndImprintAgain)
{
    startGame();
    Server_Card *source = put(players[0], "Test Bear");
    Server_Card *a = put(players[0], "Test Bear", ZoneNames::EXILE);
    ASSERT_NE(a, nullptr);
    GameEventStorage ges;
    QList<ResolveUndoStep> undo;
    effecthandlers::makeImprintEffect(source, {a})->execute(ges, undo);
    EXPECT_EQ(source->getImprintedCards(), QList<Server_Card *>({a}));
    // undo puts the previous (empty) list back, then the same card is imprinted again
    source->setImprintedCards({});
    EXPECT_TRUE(source->getImprintedCards().isEmpty());
    undo.clear();
    effecthandlers::makeImprintEffect(source, {a})->execute(ges, undo);
    EXPECT_EQ(source->getImprintedCards(), QList<Server_Card *>({a}));
    // a record that undo takes of a card already put back reads back
    source->setImprintedCards(source->getImprintedCards());
    EXPECT_EQ(source->getImprintedCards(), QList<Server_Card *>({a}));
}

TEST_F(ObjectMemoryTest, LaterLinkMoveOfAnImprintedCardIsKeptAtTheEndOfTheResolve)
{
    startGame();
    Server_Card *source = put(players[0], "Test Bear");
    Server_Card *a = put(players[0], "Test Bear", ZoneNames::EXILE);
    ASSERT_NE(a, nullptr);
    GameEventStorage ges;
    QList<ResolveUndoStep> undo;
    auto imprint = effecthandlers::makeImprintEffect(source, {a});
    imprint->execute(ges, undo);
    sendTo(players[0], a, ZoneNames::HAND); // a later link of the same resolve moves it
    imprint->finish();
    EXPECT_EQ(source->getImprintedCards(), QList<Server_Card *>({a}));
    // a move in a later resolve is still a new object
    sendTo(players[0], a, ZoneNames::GRAVE);
    EXPECT_TRUE(source->getImprintedCards().isEmpty());
}

// F3-3: remembered on the permanent.
static void undoAll(Server_Game *game, QList<ResolveUndoStep> &steps)
{
    GameEventStorage ges;
    for (int i = steps.size() - 1; i >= 0; --i) {
        ASSERT_TRUE(steps[i].kind == ResolveUndoStep::Handler);
        EffectHandlerRegistry::instance().findFamily(steps[i].handler)->undo(game, steps[i], ges);
    }
    steps.clear();
}

using effecthandlers::makeRememberEffect;
using effecthandlers::RememberMode;

TEST_F(ObjectMemoryTest, FreshPermanentRemembersNothingAndIsUnknown)
{
    startGame();
    Server_Card *source = put(players[0], "Test Bear");
    EXPECT_TRUE(source->getRememberedCards().isEmpty());
    EXPECT_TRUE(source->getRememberedPlayers().isEmpty());
    EXPECT_FALSE(source->isRememberedKnown());
}

TEST_F(ObjectMemoryTest, RememberReplaceWritesCardsAndPlayersAndMakesThemKnown)
{
    startGame();
    Server_Card *source = put(players[0], "Test Bear");
    Server_Card *a = put(players[0], "Test Bear", ZoneNames::EXILE);
    Server_Card *b = put(players[1], "Test Bear", ZoneNames::GRAVE);
    ASSERT_TRUE(a && b);
    GameEventStorage ges;
    QList<ResolveUndoStep> undo;
    makeRememberEffect(source, {a}, {1}, RememberMode::Replace)->execute(ges, undo);
    EXPECT_EQ(source->getRememberedCards(), QList<Server_Card *>({a}));
    EXPECT_EQ(source->getRememberedPlayers(), QList<int>({1}));
    EXPECT_TRUE(source->isRememberedKnown());
    makeRememberEffect(source, {b}, {2}, RememberMode::Replace)->execute(ges, undo);
    EXPECT_EQ(source->getRememberedCards(), QList<Server_Card *>({b}));
    EXPECT_EQ(source->getRememberedPlayers(), QList<int>({2}));
    EXPECT_EQ(undo.size(), 2);
    undoAll(game, undo);
    EXPECT_TRUE(source->getRememberedCards().isEmpty());
    EXPECT_TRUE(source->getRememberedPlayers().isEmpty());
    EXPECT_FALSE(source->isRememberedKnown());
}

TEST_F(ObjectMemoryTest, RememberAppendAddsWithoutDuplicatesAndUndoes)
{
    startGame();
    Server_Card *source = put(players[0], "Test Bear");
    Server_Card *a = put(players[0], "Test Bear", ZoneNames::EXILE);
    Server_Card *b = put(players[0], "Test Bear", ZoneNames::GRAVE);
    ASSERT_TRUE(a && b);
    GameEventStorage ges;
    QList<ResolveUndoStep> undo;
    makeRememberEffect(source, {a}, {1}, RememberMode::Replace)->execute(ges, undo);
    makeRememberEffect(source, {a, b}, {1, 2}, RememberMode::Append)->execute(ges, undo);
    EXPECT_EQ(source->getRememberedCards(), QList<Server_Card *>({a, b}));
    EXPECT_EQ(source->getRememberedPlayers(), QList<int>({1, 2}));
    EXPECT_TRUE(source->isRememberedKnown());
    // undo only the append: the replace stays
    QList<ResolveUndoStep> last{undo.last()};
    undoAll(game, last);
    EXPECT_EQ(source->getRememberedCards(), QList<Server_Card *>({a}));
    EXPECT_EQ(source->getRememberedPlayers(), QList<int>({1}));
    EXPECT_TRUE(source->isRememberedKnown());
}

TEST_F(ObjectMemoryTest, AppendToAnUnknownMemoryStaysUnknown)
{
    startGame();
    Server_Card *source = put(players[0], "Test Bear");
    Server_Card *a = put(players[0], "Test Bear", ZoneNames::EXILE);
    ASSERT_NE(a, nullptr);
    GameEventStorage ges;
    QList<ResolveUndoStep> undo;
    makeRememberEffect(source, {a}, {}, RememberMode::Append)->execute(ges, undo);
    EXPECT_FALSE(source->isRememberedKnown());
}

TEST_F(ObjectMemoryTest, RememberClearEmptiesAndMakesTheEmptyMemoryKnown)
{
    startGame();
    Server_Card *source = put(players[0], "Test Bear");
    Server_Card *a = put(players[0], "Test Bear", ZoneNames::EXILE);
    ASSERT_NE(a, nullptr);
    GameEventStorage ges;
    QList<ResolveUndoStep> undo;
    makeRememberEffect(source, {a}, {1}, RememberMode::Replace)->execute(ges, undo);
    undo.clear();
    makeRememberEffect(source, {a}, {2}, RememberMode::Clear)->execute(ges, undo); // the arguments are ignored
    EXPECT_TRUE(source->getRememberedCards().isEmpty());
    EXPECT_TRUE(source->getRememberedPlayers().isEmpty());
    EXPECT_TRUE(source->isRememberedKnown()); // "nothing remembered" is an answer, not "unknown"
    undoAll(game, undo);
    EXPECT_EQ(source->getRememberedCards(), QList<Server_Card *>({a}));
    EXPECT_EQ(source->getRememberedPlayers(), QList<int>({1}));
}

TEST_F(ObjectMemoryTest, ClearUndoRestoresAnUnknownMemory)
{
    startGame();
    Server_Card *source = put(players[0], "Test Bear");
    GameEventStorage ges;
    QList<ResolveUndoStep> undo;
    makeRememberEffect(source, {}, {}, RememberMode::Clear)->execute(ges, undo);
    EXPECT_TRUE(source->isRememberedKnown());
    undoAll(game, undo);
    EXPECT_FALSE(source->isRememberedKnown());
}

TEST_F(ObjectMemoryTest, SourceLeavingBeforeTheStepRunsWritesNothing)
{
    startGame();
    Server_Card *source = put(players[0], "Test Bear");
    Server_Card *a = put(players[0], "Test Bear", ZoneNames::EXILE);
    ASSERT_NE(a, nullptr);
    sendTo(players[0], source, ZoneNames::GRAVE);
    GameEventStorage ges;
    QList<ResolveUndoStep> undo;
    makeRememberEffect(source, {a}, {1}, RememberMode::Replace)->execute(ges, undo);
    EXPECT_TRUE(undo.isEmpty());
    EXPECT_TRUE(source->getRememberedCards().isEmpty());
    EXPECT_FALSE(source->isRememberedKnown());
}

TEST_F(ObjectMemoryTest, LeavingAndReturningStartsEmptyAndUnknown)
{
    startGame();
    Server_Card *source = put(players[0], "Test Bear");
    Server_Card *a = put(players[0], "Test Bear", ZoneNames::EXILE);
    ASSERT_NE(a, nullptr);
    GameEventStorage ges;
    QList<ResolveUndoStep> undo;
    makeRememberEffect(source, {a}, {1}, RememberMode::Replace)->execute(ges, undo);
    const int id = source->getId();
    sendTo(players[0], source, ZoneNames::HAND);
    Server_Card *back = zone(players[0], ZoneNames::HAND)->getCard(id);
    ASSERT_NE(back, nullptr);
    sendTo(players[0], back, ZoneNames::TABLE);
    EXPECT_TRUE(back->getRememberedCards().isEmpty());
    EXPECT_TRUE(back->getRememberedPlayers().isEmpty());
    EXPECT_FALSE(back->isRememberedKnown());
}

TEST_F(ObjectMemoryTest, RememberedCardThatMovedIsANewObject)
{
    startGame();
    Server_Card *source = put(players[0], "Test Bear");
    Server_Card *a = put(players[0], "Test Bear", ZoneNames::EXILE);
    ASSERT_NE(a, nullptr);
    GameEventStorage ges;
    QList<ResolveUndoStep> undo;
    makeRememberEffect(source, {a}, {}, RememberMode::Replace)->execute(ges, undo);
    sendTo(players[0], a, ZoneNames::HAND);
    EXPECT_TRUE(source->getRememberedCards().isEmpty());
}

TEST_F(ObjectMemoryTest, PhasingOutAndInKeepsWhatIsRemembered)
{
    startGame();
    Server_Card *source = put(players[0], "Test Bear");
    Server_Card *a = put(players[0], "Test Bear", ZoneNames::EXILE);
    ASSERT_NE(a, nullptr);
    GameEventStorage ges;
    QList<ResolveUndoStep> undo;
    makeRememberEffect(source, {a}, {1}, RememberMode::Replace)->execute(ges, undo);
    phasing::phaseOut(ges, source);
    ASSERT_TRUE(source->getPhasedOut());
    EXPECT_EQ(source->getRememberedCards(), QList<Server_Card *>({a})); // CR 702.26d: not a zone change
    phasing::phaseIn(ges, source);
    EXPECT_EQ(source->getRememberedCards(), QList<Server_Card *>({a}));
    EXPECT_EQ(source->getRememberedPlayers(), QList<int>({1}));
    EXPECT_TRUE(source->isRememberedKnown());
}

TEST_F(ObjectMemoryTest, SnapshotRestoreCoversTheRememberedMemory)
{
    startGame();
    Server_Card *source = put(players[0], "Test Bear");
    Server_Card *a = put(players[0], "Test Bear", ZoneNames::EXILE);
    ASSERT_NE(a, nullptr);
    const CardRulesState snap = source->snapshotRules();
    source->setRemembered({a}, {1}, true);
    source->restoreRules(snap);
    EXPECT_TRUE(source->getRememberedCards().isEmpty());
    EXPECT_FALSE(source->isRememberedKnown());
}

TEST_F(ObjectMemoryTest, ChainThatRemembersIsWrittenOntoThePermanentThatReadsItElsewhere)
{
    startGame();
    Server_Card *source = put(players[0], "Test Keeper");
    ASSERT_NE(source, nullptr);
    EXPECT_FALSE(source->isRememberedKnown());
    GameEventStorage ges;
    const int handBefore = zone(players[0], ZoneNames::HAND)->getCards().size();
    ASSERT_EQ(activateAndResolve(source, 0, ges), Response::RespOk);
    ASSERT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore + 1);
    EXPECT_TRUE(source->isRememberedKnown());
    EXPECT_EQ(source->getRememberedCards().size(), 1);
    EXPECT_TRUE(zone(players[0], ZoneNames::HAND)->getCards().contains(source->getRememberedCards().first()));
    // a second run grows the set until something clears it (Forge keeps remembering)
    GameEventStorage ges2;
    ASSERT_EQ(activateAndResolve(source, 0, ges2), Response::RespOk);
    EXPECT_EQ(source->getRememberedCards().size(), 2);
}

TEST_F(ObjectMemoryTest, UndoingTheResolveForgetsWhatItWrote)
{
    startGame();
    Server_Card *source = put(players[0], "Test Keeper");
    ASSERT_NE(source, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(activateAndResolve(source, 0, ges), Response::RespOk);
    ASSERT_TRUE(source->isRememberedKnown());
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_TRUE(source->getRememberedCards().isEmpty());
    EXPECT_FALSE(source->isRememberedKnown());
}

TEST_F(ObjectMemoryTest, ClearRememberedInTheChainClearsTheStoredSetToo)
{
    startGame();
    Server_Card *source = put(players[0], "Test Sweeper");
    ASSERT_NE(source, nullptr);
    Server_Card *old = put(players[0], "Test Bear", ZoneNames::EXILE);
    ASSERT_NE(old, nullptr);
    source->setRemembered({old}, {}, true);
    GameEventStorage ges;
    ASSERT_EQ(activateAndResolve(source, 0, ges), Response::RespOk);
    EXPECT_TRUE(source->getRememberedCards().isEmpty());
    EXPECT_TRUE(source->isRememberedKnown()); // "nothing remembered" is an answer
}

TEST_F(ObjectMemoryTest, PermanentWhoseMemoryNoOtherAbilityReadsKeepsNothing)
{
    startGame();
    Server_Card *source = put(players[0], "Test Loner");
    ASSERT_NE(source, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(activateAndResolve(source, 0, ges), Response::RespOk);
    EXPECT_TRUE(source->getRememberedCards().isEmpty());
    EXPECT_FALSE(source->isRememberedKnown());
}

TEST_F(ObjectMemoryTest, FaceWithARememberingAbilityTheServerCannotRunNeverClaimsToKnow)
{
    startGame();
    Server_Card *source = put(players[0], "Test Refuser");
    ASSERT_NE(source, nullptr);
    GameEventStorage ges;
    // ability 0 itself resolves, but a sibling remembering ability is manual, so the server writes nothing
    ASSERT_EQ(activateAndResolve(source, 0, ges), Response::RespOk);
    EXPECT_FALSE(source->isRememberedKnown());
    EXPECT_TRUE(source->getRememberedCards().isEmpty());
}

TEST_F(ObjectMemoryTest, LeavingAndReturningClearsTheMissedFlag)
{
    startGame();
    Server_Card *source = put(players[0], "Test Bear");
    source->markRememberedMissed();
    ASSERT_TRUE(source->isRememberedMissed());
    const int id = source->getId();
    sendTo(players[0], source, ZoneNames::HAND);
    Server_Card *back = zone(players[0], ZoneNames::HAND)->getCard(id);
    ASSERT_NE(back, nullptr);
    sendTo(players[0], back, ZoneNames::TABLE);
    EXPECT_FALSE(back->isRememberedMissed());
}

TEST_F(ObjectMemoryTest, TokensTheChainMakesAreWrittenOnceTheyExist)
{
    startGame();
    Server_Card *source = put(players[0], "Test Tokener");
    ASSERT_NE(source, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(activateAndResolve(source, 0, ges), Response::RespOk);
    EXPECT_TRUE(source->isRememberedKnown());
    EXPECT_FALSE(source->isRememberedMissed());
    const QList<Server_Card *> kept = source->getRememberedCards();
    ASSERT_EQ(kept.size(), 1);
    EXPECT_EQ(kept[0]->getName(), QString("Test Token"));
    EXPECT_EQ(kept[0]->getZone()->getName(), QString(ZoneNames::TABLE));
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_TRUE(source->getRememberedCards().isEmpty());
    EXPECT_FALSE(source->isRememberedKnown());
}

TEST_F(ObjectMemoryTest, SecondTokenResolveAddsToTheTokensAlreadyRemembered)
{
    startGame();
    Server_Card *source = put(players[0], "Test Tokener");
    ASSERT_NE(source, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(activateAndResolve(source, 0, ges), Response::RespOk);
    ASSERT_EQ(activateAndResolve(source, 0, ges), Response::RespOk);
    EXPECT_EQ(source->getRememberedCards().size(), 2);
}

TEST_F(ObjectMemoryTest, RefusedReflexiveOfferMarksTheMemoryUnknown)
{
    startGame();
    Server_Card *source = put(players[0], "Test Reflexer");
    ASSERT_NE(source, nullptr);
    source->setRemembered({}, {}, true);
    GameEventStorage ges;
    ASSERT_EQ(activateAndResolve(source, 0, ges), Response::RespOk);
    Server_Card *offer = zone(players[0], ZoneNames::STACK)->getCards().last();
    ASSERT_TRUE(offer->isOfferedTrigger());
    ASSERT_EQ(offer->getOfferedTrigger(), rules::kImmediateTriggerOffer);
    ASSERT_EQ(offer->getOfferedTriggerSource(), source);
    offer->setOfferedTriggerSvar("TrigBad"); // a chain that remembers, the server does not run
    EXPECT_EQ(resolve(players[0], offer, ges), Response::RespContextError);
    EXPECT_TRUE(source->isRememberedMissed());
    EXPECT_FALSE(source->isRememberedKnown());
}

// F3-5: reading it back.
rules::FaceSupport supportOfScript(const char *text)
{
    return rules::checkSupport(rules::CardScript::parse(QString::fromLatin1(text)).faces.first());
}

TEST_F(ObjectMemoryTest, ReaderOnAFaceThatRemembersElsewhereIsAutomated)
{
    for (const char *script : {kReadScripts[0][1], kReadScripts[1][1]}) {
        const rules::FaceSupport support = supportOfScript(script);
        ASSERT_EQ(support.abilities.size(), 2);
        EXPECT_TRUE(support.abilities[1].supported) << script;
    }
}

TEST_F(ObjectMemoryTest, ReaderStaysManualWhenNothingOnTheFaceRemembersOrAWriterIsManual)
{
    const rules::FaceSupport lone = supportOfScript(kReadScripts[6][1]);
    ASSERT_EQ(lone.abilities.size(), 1);
    EXPECT_FALSE(lone.abilities[0].supported);
    const rules::FaceSupport mixed = supportOfScript(kReadScripts[2][1]);
    ASSERT_EQ(mixed.abilities.size(), 2);
    EXPECT_FALSE(mixed.abilities[0].supported);
    EXPECT_FALSE(mixed.abilities[1].supported);
}

TEST_F(ObjectMemoryTest, SupportAnswersAreTheSameWhateverOrderTheyAreAsked)
{
    // memoryUseOf runs checkSupport itself; neither answer may be left behind by the other
    const char *mixer = kReadScripts[2][1];
    const rules::CardScript script = rules::CardScript::parse(QString::fromLatin1(mixer));
    const rules::MemoryUse use = rules::memoryUseOf(script.faces.first());
    EXPECT_TRUE(use.persistsRemembered);
    EXPECT_TRUE(use.writerUnsupported);
    EXPECT_FALSE(rules::checkSupport(script.faces.first()).abilities[1].supported);
    const rules::CardScript good = rules::CardScript::parse(QString::fromLatin1(kReadScripts[1][1]));
    EXPECT_TRUE(rules::checkSupport(good.faces.first()).abilities[1].supported);
    EXPECT_TRUE(rules::readsStoredMemory(good.faces.first()));
}

TEST_F(ObjectMemoryTest, OneAbilityRemembersAndTheOtherActsOnTheRememberedCard)
{
    startGame();
    Server_Card *source = put(players[0], "Test Warden");
    ASSERT_NE(source, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(activateAndResolve(source, 0, ges), Response::RespOk);
    ASSERT_EQ(source->getRememberedCards().size(), 1);
    Server_Card *token = source->getRememberedCards().first();
    ASSERT_FALSE(token->getTapped());
    GameEventStorage ges2;
    ASSERT_EQ(activateAndResolve(source, 1, ges2), Response::RespOk) << refusalOf(ges2).toStdString();
    EXPECT_TRUE(token->getTapped());
}

TEST_F(ObjectMemoryTest, UndoOfTheReadThenOfTheWrite)
{
    startGame();
    Server_Card *source = put(players[0], "Test Warden");
    ASSERT_NE(source, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(activateAndResolve(source, 0, ges), Response::RespOk);
    Server_Card *token = source->getRememberedCards().first();
    GameEventStorage ges2;
    ASSERT_EQ(activateAndResolve(source, 1, ges2), Response::RespOk) << refusalOf(ges2).toStdString();
    ASSERT_TRUE(token->getTapped());
    GameEventStorage undo1;
    ASSERT_EQ(undoResolve(players[0], undo1), Response::RespOk);
    EXPECT_FALSE(token->getTapped());
    EXPECT_EQ(source->getRememberedCards().size(), 1);
    GameEventStorage undo2;
    ASSERT_EQ(undoResolve(players[0], undo2), Response::RespOk);
    EXPECT_TRUE(source->getRememberedCards().isEmpty());
    EXPECT_FALSE(source->isRememberedKnown());
}

TEST_F(ObjectMemoryTest, RememberedCardThatLeftBeforeTheReadIsLeftAlone)
{
    startGame();
    Server_Card *source = put(players[0], "Test Warden");
    ASSERT_NE(source, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(activateAndResolve(source, 0, ges), Response::RespOk);
    Server_Card *other = put(players[0], "Test Bear");
    ASSERT_NE(other, nullptr);
    sendTo(players[0], source->getRememberedCards().first(), ZoneNames::HAND); // the token ceases to exist
    ASSERT_TRUE(source->getRememberedCards().isEmpty());
    GameEventStorage ges2;
    ASSERT_EQ(activateAndResolve(source, 1, ges2), Response::RespOk) << refusalOf(ges2).toStdString();
    EXPECT_FALSE(other->getTapped()); // only what is still remembered is acted on
}

TEST_F(ObjectMemoryTest, TwoCopiesOfThePermanentKeepSeparateMemory)
{
    startGame();
    Server_Card *first = put(players[0], "Test Gater");
    ASSERT_NE(first, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(activateAndResolve(first, 0, ges), Response::RespOk);
    // a second copy that wrote nothing remembers nothing, so its gate is false while the first still reads its own
    Server_Card *second = put(players[0], "Test Gater");
    ASSERT_NE(second, nullptr);
    ASSERT_NE(second, first);
    EXPECT_FALSE(second->isRememberedKnown());
    const int before = life(players[0]);
    GameEventStorage ges2;
    ASSERT_EQ(activateAndResolve(second, 1, ges2), Response::RespOk) << refusalOf(ges2).toStdString();
    EXPECT_EQ(life(players[0]), before);
    GameEventStorage ges3;
    ASSERT_EQ(activateAndResolve(first, 1, ges3), Response::RespOk);
    EXPECT_EQ(life(players[0]), before + 3);
}

TEST_F(ObjectMemoryTest, ConditionDefinedRememberedReadsTheStoredCards)
{
    startGame();
    Server_Card *source = put(players[0], "Test Gater");
    ASSERT_NE(source, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(activateAndResolve(source, 0, ges), Response::RespOk);
    const int before = life(players[0]);
    GameEventStorage ges2;
    ASSERT_EQ(activateAndResolve(source, 1, ges2), Response::RespOk);
    EXPECT_EQ(life(players[0]), before + 3);
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(life(players[0]), before);
}

TEST_F(ObjectMemoryTest, ConditionDefinedRememberedWithNothingLeftDoesNothing)
{
    startGame();
    Server_Card *source = put(players[0], "Test Gater");
    ASSERT_NE(source, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(activateAndResolve(source, 0, ges), Response::RespOk);
    sendTo(players[0], source->getRememberedCards().first(), ZoneNames::EXILE); // a new object now
    const int before = life(players[0]);
    GameEventStorage ges2;
    ASSERT_EQ(activateAndResolve(source, 1, ges2), Response::RespOk);
    EXPECT_EQ(life(players[0]), before); // "nothing remembered" is an answer: the gate is false
}

TEST_F(ObjectMemoryTest, UnknownMemoryRefusesTheRead)
{
    startGame();
    Server_Card *source = put(players[0], "Test Warden");
    ASSERT_NE(source, nullptr);
    ASSERT_FALSE(source->isRememberedKnown());
    const int handBefore = zone(players[0], ZoneNames::HAND)->getCards().size();
    GameEventStorage ges;
    EXPECT_EQ(activateAndResolve(source, 1, ges), Response::RespContextError);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore);
}

TEST_F(ObjectMemoryTest, ReadAfterThePermanentLeftIsStillRefused)
{
    startGame();
    Server_Card *source = put(players[0], "Test Gater");
    ASSERT_NE(source, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(activateAndResolve(source, 0, ges), Response::RespOk);
    Command_ActivateAbility cmd;
    cmd.set_card_id(source->getId());
    cmd.set_ability_index(1);
    ResponseContainer rc(0);
    ASSERT_EQ(players[0]->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
    Server_Card *token = zone(players[0], ZoneNames::STACK)->getCards().last();
    sendTo(players[0], source, ZoneNames::GRAVE); // the permanent is gone when the ability resolves
    const int before = life(players[0]);
    EXPECT_EQ(resolve(players[0], token, ges), Response::RespContextError);
    EXPECT_EQ(life(players[0]), before);
}

TEST_F(ObjectMemoryTest, ChangeZoneMovesTheCardsAnotherAbilityRemembered)
{
    startGame();
    Server_Card *source = put(players[0], "Test Binner");
    ASSERT_NE(source, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(activateAndResolve(source, 0, ges), Response::RespOk);
    ASSERT_EQ(source->getRememberedCards().size(), 1);
    Server_Card *drawn = source->getRememberedCards().first();
    ASSERT_EQ(drawn->getZone()->getName(), QString(ZoneNames::HAND));
    GameEventStorage ges2;
    ASSERT_EQ(activateAndResolve(source, 1, ges2), Response::RespOk) << refusalOf(ges2).toStdString();
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 1);
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_TRUE(zone(players[0], ZoneNames::GRAVE)->getCards().isEmpty());
    EXPECT_EQ(drawn->getZone()->getName(), QString(ZoneNames::HAND));
}

TEST_F(ObjectMemoryTest, ChangeZoneOfAStoredCardThatMovedMovesNothing)
{
    startGame();
    Server_Card *source = put(players[0], "Test Binner");
    ASSERT_NE(source, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(activateAndResolve(source, 0, ges), Response::RespOk);
    sendTo(players[0], source->getRememberedCards().first(), ZoneNames::EXILE); // a new object now
    ASSERT_TRUE(source->getRememberedCards().isEmpty());
    GameEventStorage ges2;
    ASSERT_EQ(activateAndResolve(source, 1, ges2), Response::RespOk) << refusalOf(ges2).toStdString();
    EXPECT_TRUE(zone(players[0], ZoneNames::GRAVE)->getCards().isEmpty());
    EXPECT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().size(), 1);
}

TEST_F(ObjectMemoryTest, ChangeZoneFromTheBattlefieldMovesTheStoredPermanent)
{
    startGame();
    Server_Card *source = put(players[0], "Test Recaller");
    ASSERT_NE(source, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(activateAndResolve(source, 0, ges), Response::RespOk);
    const int tableBefore = zone(players[0], ZoneNames::TABLE)->getCards().size();
    GameEventStorage ges2;
    ASSERT_EQ(activateAndResolve(source, 1, ges2), Response::RespOk) << refusalOf(ges2).toStdString();
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), tableBefore - 1);
}

TEST_F(ObjectMemoryTest, ChangeZoneReadWithUnknownMemoryIsRefused)
{
    startGame();
    Server_Card *source = put(players[0], "Test Binner");
    ASSERT_NE(source, nullptr);
    ASSERT_FALSE(source->isRememberedKnown());
    GameEventStorage ges;
    EXPECT_EQ(activateAndResolve(source, 1, ges), Response::RespContextError);
    EXPECT_TRUE(zone(players[0], ZoneNames::GRAVE)->getCards().isEmpty());
}

TEST_F(ObjectMemoryTest, ImmediateTriggerGateReadsTheStoredCards)
{
    const rules::FaceSupport support = supportOfScript(kReadScripts[5][1]);
    ASSERT_EQ(support.abilities.size(), 2);
    EXPECT_TRUE(support.abilities[1].supported);
    startGame();
    Server_Card *source = put(players[0], "Test Echoer");
    ASSERT_NE(source, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(activateAndResolve(source, 0, ges), Response::RespOk);
    GameEventStorage ges2;
    ASSERT_EQ(activateAndResolve(source, 1, ges2), Response::RespOk) << refusalOf(ges2).toStdString();
    EXPECT_EQ(reflexiveTriggers(), 1);
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(reflexiveTriggers(), 0);
}

TEST_F(ObjectMemoryTest, ImmediateTriggerGateWithNothingLeftPutsNoTriggerOnTheStack)
{
    startGame();
    Server_Card *source = put(players[0], "Test Echoer");
    ASSERT_NE(source, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(activateAndResolve(source, 0, ges), Response::RespOk);
    sendTo(players[0], source->getRememberedCards().first(), ZoneNames::EXILE);
    GameEventStorage ges2;
    ASSERT_EQ(activateAndResolve(source, 1, ges2), Response::RespOk) << refusalOf(ges2).toStdString();
    EXPECT_EQ(reflexiveTriggers(), 0);
}

TEST_F(ObjectMemoryTest, ImmediateTriggerGateWithUnknownMemoryIsRefused)
{
    startGame();
    Server_Card *source = put(players[0], "Test Echoer");
    ASSERT_NE(source, nullptr);
    GameEventStorage ges;
    EXPECT_EQ(activateAndResolve(source, 1, ges), Response::RespContextError);
}

// A move as a client sends it, so triggers the move sets off are offered (a bare moveCard() offers none).
static void moveByCommand(Server_Player *player, Server_Card *card, const char *to)
{
    GameCommand command;
    auto *move = command.MutableExtension(Command_MoveCard::ext);
    move->set_start_player_id(player->getPlayerId());
    move->set_start_zone(card->getZone()->getName().toStdString());
    move->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
    move->set_target_player_id(player->getPlayerId());
    move->set_target_zone(to);
    move->set_x(0);
    move->set_y(0);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
}

TEST_F(ObjectMemoryTest, LeaveTriggerReadsWhatThePermanentRememberedAsItLeft)
{
    startGame();
    Server_Card *source = put(players[0], "Test Leaver");
    ASSERT_NE(source, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(activateAndResolve(source, 0, ges), Response::RespOk);
    ASSERT_EQ(source->getRememberedCards().size(), 1);
    Server_Card *token = source->getRememberedCards().first();
    moveByCommand(players[0], source, ZoneNames::GRAVE);
    ASSERT_TRUE(source->getRememberedCards().isEmpty()); // the reset ran
    const QList<Server_Card *> offers = offeredTriggers();
    ASSERT_EQ(offers.size(), 1);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], offers.first(), ges2), Response::RespOk) << refusalOf(ges2).toStdString();
    EXPECT_TRUE(token->getTapped());
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_FALSE(token->getTapped());
}

TEST_F(ObjectMemoryTest, EachLeaveTriggerReadsTheMemoryOfItsOwnLeaving)
{
    startGame();
    Server_Card *source = put(players[0], "Test Leaver");
    ASSERT_NE(source, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(activateAndResolve(source, 0, ges), Response::RespOk);
    Server_Card *first = source->getRememberedCards().first();
    moveByCommand(players[0], source, ZoneNames::GRAVE);
    moveByCommand(players[0], source, ZoneNames::TABLE); // returns before the first trigger resolves
    ASSERT_TRUE(source->getRememberedCards().isEmpty());
    GameEventStorage ges2;
    ASSERT_EQ(activateAndResolve(source, 0, ges2), Response::RespOk);
    ASSERT_EQ(source->getRememberedCards().size(), 1);
    Server_Card *second = source->getRememberedCards().first();
    ASSERT_NE(first, second);
    moveByCommand(players[0], source, ZoneNames::GRAVE);
    const QList<Server_Card *> offers = offeredTriggers();
    ASSERT_EQ(offers.size(), 2);
    GameEventStorage ges3;
    ASSERT_EQ(resolve(players[0], offers[1], ges3), Response::RespOk) << refusalOf(ges3).toStdString();
    EXPECT_TRUE(second->getTapped());
    EXPECT_FALSE(first->getTapped());
    GameEventStorage ges4;
    ASSERT_EQ(resolve(players[0], offers[0], ges4), Response::RespOk) << refusalOf(ges4).toStdString();
    EXPECT_TRUE(first->getTapped());
}

TEST_F(ObjectMemoryTest, LeaveTriggerWithUnknownMemoryIsRefused)
{
    startGame();
    Server_Card *source = put(players[0], "Test Leaver");
    ASSERT_NE(source, nullptr);
    moveByCommand(players[0], source, ZoneNames::GRAVE);
    const QList<Server_Card *> offers = offeredTriggers();
    ASSERT_EQ(offers.size(), 1);
    const int graveBefore = zone(players[0], ZoneNames::GRAVE)->getCards().size();
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], offers.first(), ges), Response::RespContextError);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), graveBefore);
}

TEST_F(ObjectMemoryTest, LeaveTriggerReadsTheCardImprintedAsItLeft)
{
    startGame();
    Server_Card *source = put(players[0], "Test Imprinter");
    Server_Card *kept = put(players[0], "Test Bear", ZoneNames::EXILE);
    ASSERT_NE(source, nullptr);
    ASSERT_NE(kept, nullptr);
    source->setImprintedCards({kept});
    moveByCommand(players[0], source, ZoneNames::GRAVE);
    const QList<Server_Card *> offers = offeredTriggers();
    ASSERT_EQ(offers.size(), 1);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offers.first(), ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(kept->getZone()->getName(), QString(ZoneNames::GRAVE));
}

TEST_F(ObjectMemoryTest, DepartedMemoryIsOnlyReadAtTheCountOfItsOwnLeaving)
{
    startGame();
    Server_Card *source = put(players[0], "Test Leaver");
    ASSERT_NE(source, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(activateAndResolve(source, 0, ges), Response::RespOk);
    const int leavingCount = source->getZoneChanges();
    moveByCommand(players[0], source, ZoneNames::GRAVE);
    const auto view = source->departedMemoryAt(leavingCount);
    ASSERT_TRUE(view.has_value());
    EXPECT_TRUE(view->known);
    EXPECT_EQ(view->cards.size(), 1);
    EXPECT_FALSE(source->departedMemoryAt(leavingCount + 1).has_value());
    EXPECT_FALSE(source->departedMemoryAt(-1).has_value());
}

// F3-11
TEST_F(ObjectMemoryTest, ConditionDefinedRememberedLKIReadsTheStoredCards)
{
    const rules::FaceSupport support = supportOfScript(kReadScripts[9][1]);
    ASSERT_EQ(support.abilities.size(), 5);
    EXPECT_TRUE(support.abilities[1].supported);
    EXPECT_TRUE(support.abilities[2].supported);
    EXPECT_FALSE(support.abilities[3].supported); // control is last-known state the server does not keep
    EXPECT_TRUE(support.abilities[4].supported);
    startGame();
    Server_Card *source = put(players[0], "Test LkiGater");
    ASSERT_NE(source, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(activateAndResolve(source, 0, ges), Response::RespOk);
    const int before = life(players[0]);
    GameEventStorage ges2;
    ASSERT_EQ(activateAndResolve(source, 1, ges2), Response::RespOk) << refusalOf(ges2).toStdString();
    EXPECT_EQ(life(players[0]), before + 3);
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(life(players[0]), before);
}

TEST_F(ObjectMemoryTest, ConditionDefinedRememberedLKISelectorThatFailsSkipsTheLink)
{
    startGame();
    Server_Card *source = put(players[0], "Test LkiGater");
    ASSERT_NE(source, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(activateAndResolve(source, 0, ges), Response::RespOk);
    const int before = life(players[0]);
    GameEventStorage ges2;
    ASSERT_EQ(activateAndResolve(source, 2, ges2), Response::RespOk) << refusalOf(ges2).toStdString();
    EXPECT_EQ(life(players[0]), before); // the drawn card is no land
}

TEST_F(ObjectMemoryTest, ConditionDefinedRememberedLKIOnControlStaysManual)
{
    startGame();
    Server_Card *source = put(players[0], "Test LkiGater");
    ASSERT_NE(source, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(activateAndResolve(source, 0, ges), Response::RespOk);
    const int before = life(players[0]);
    GameEventStorage ges2;
    activateAndResolve(source, 3, ges2); // a manual ability: the server applies nothing
    EXPECT_EQ(life(players[0]), before);
}

TEST_F(ObjectMemoryTest, ConditionDefinedRememberedLKICombatStateSelectorsAreUnsupported)
{
    // A departed card's blocked flag is not kept, so Blocked / Unblocked refuse like Attacking / Blocking.
    for (const char *selector : {"Creature.Blocked", "Creature.Unblocked", "Creature.Attacking", "Creature.Blocking"}) {
        const QByteArray script = QByteArray("Name:Test Blk\nManaCost:1\nTypes:Creature Bear\nPT:1/1\n"
                                             "A:AB$ Draw | Cost$ 0 | NumCards$ 1 | RememberDrawn$ True\n"
                                             "A:AB$ GainLife | Cost$ 0 | LifeAmount$ 3 | "
                                             "ConditionDefined$ RememberedLKI | ConditionPresent$ ") +
                                  selector + "\n";
        const rules::FaceSupport support = supportOfScript(script.constData());
        ASSERT_EQ(support.abilities.size(), 2) << selector;
        EXPECT_FALSE(support.abilities[1].supported) << selector;
    }
}

TEST_F(ObjectMemoryTest, ConditionDefinedRememberedLKIOnUnwrittenMemoryDoesNothing)
{
    startGame();
    Server_Card *source = put(players[0], "Test LkiGater");
    ASSERT_NE(source, nullptr);
    const int before = life(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(activateAndResolve(source, 1, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[0]), before);
}

TEST_F(ObjectMemoryTest, ConditionDefinedRememberedLKIOnUnknownMemoryRefuses)
{
    startGame();
    Server_Card *source = put(players[0], "Test LkiGater");
    ASSERT_NE(source, nullptr);
    source->markRememberedMissed(); // a player did the remembering by hand
    const int before = life(players[0]);
    GameEventStorage ges;
    EXPECT_EQ(activateAndResolve(source, 1, ges), Response::RespContextError);
    EXPECT_EQ(life(players[0]), before);
}

TEST_F(ObjectMemoryTest, ImmediateTriggerRememberedLKIGateOffersTheTrigger)
{
    startGame();
    Server_Card *source = put(players[0], "Test LkiGater");
    ASSERT_NE(source, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(activateAndResolve(source, 0, ges), Response::RespOk);
    GameEventStorage ges2;
    ASSERT_EQ(activateAndResolve(source, 4, ges2), Response::RespOk) << refusalOf(ges2).toStdString();
    EXPECT_EQ(reflexiveTriggers(), 1);
}

} // namespace

// #3928: a player who takes an offer off the stack did its effect by hand (or skipped it): the memory is unknown.
TEST_F(ObjectMemoryTest, OfferTakenOffTheStackByHandMakesTheMemoryUnknown)
{
    startGame();
    Server_Card *source = put(players[0], "Test Gater");
    ASSERT_NE(source, nullptr);
    Command_ActivateAbility activate;
    activate.set_card_id(source->getId());
    activate.set_ability_index(0);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdActivateAbility(activate, rc, ges), Response::RespOk);
    ASSERT_FALSE(zone(players[0], ZoneNames::STACK)->getCards().isEmpty());
    const int offerId = zone(players[0], ZoneNames::STACK)->getCards().last()->getId();
    EXPECT_FALSE(source->isRememberedMissed());

    Command_MoveCard move;
    move.set_start_player_id(players[0]->getPlayerId());
    move.set_start_zone(ZoneNames::STACK);
    move.mutable_cards_to_move()->add_card()->set_card_id(offerId);
    move.set_target_player_id(players[0]->getPlayerId());
    move.set_target_zone(ZoneNames::GRAVE);
    ASSERT_EQ(players[0]->cmdMoveCard(move, rc, ges), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCard(offerId), nullptr);
    EXPECT_TRUE(source->isRememberedMissed());

    const int before = life(players[0]);
    GameEventStorage readGes;
    EXPECT_EQ(activateAndResolve(source, 1, readGes), Response::RespContextError);
    EXPECT_EQ(life(players[0]), before);
}

// #3928: moving an optional trigger off the stack is how its player declines it: nothing was remembered, and what the
// permanent already remembers stays known.
TEST_F(ObjectMemoryTest, DecliningAnOptionalTriggerKeepsTheMemory)
{
    startGame();
    Server_Card *source = put(players[0], "Test Decliner");
    Server_Card *first = put(players[0], "Test Bear");
    Server_Card *second = put(players[0], "Test Bear");
    ASSERT_NE(source, nullptr);
    ASSERT_NE(first, nullptr);
    ASSERT_NE(second, nullptr);
    moveByCommand(players[0], first, ZoneNames::GRAVE);
    ASSERT_EQ(offeredTriggers().size(), 1);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offeredTriggers().first(), ges), Response::RespOk) << refusalOf(ges).toStdString();
    const QList<Server_Card *> kept = source->getRememberedCards();
    ASSERT_EQ(kept.size(), 1);

    moveByCommand(players[0], second, ZoneNames::GRAVE);
    ASSERT_EQ(offeredTriggers().size(), 1);
    moveByCommand(players[0], offeredTriggers().first(), ZoneNames::GRAVE);
    ASSERT_TRUE(offeredTriggers().isEmpty());
    EXPECT_FALSE(source->isRememberedMissed());
    EXPECT_TRUE(source->isRememberedKnown());
    EXPECT_EQ(source->getRememberedCards(), kept);

    const int before = life(players[0]);
    GameEventStorage readGes;
    ASSERT_EQ(activateAndResolve(source, 0, readGes), Response::RespOk) << refusalOf(readGes).toStdString();
    EXPECT_EQ(life(players[0]), before + 3);
}

// #3928: undoing an older write puts back what was remembered before it, but the step missed since stays missed.
TEST_F(ObjectMemoryTest, UndoOfAnOlderWriteKeepsTheMemoryUnknown)
{
    startGame();
    Server_Card *source = put(players[0], "Test Gater");
    ASSERT_NE(source, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(activateAndResolve(source, 0, ges), Response::RespOk);
    ASSERT_EQ(activateAndResolve(source, 0, ges), Response::RespOk);
    ASSERT_TRUE(source->isRememberedKnown());
    source->markRememberedMissed(); // a third time, done by hand
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_TRUE(source->isRememberedMissed());
    EXPECT_FALSE(source->isRememberedKnown());
    GameEventStorage readGes;
    EXPECT_EQ(activateAndResolve(source, 1, readGes), Response::RespContextError);
}

// #3928: the server records the step done as a permanent enters even when it exiled nothing.
TEST_F(ObjectMemoryTest, StepDoneByTheServerAsItEntersIsKnown)
{
    startGame();
    Server_Card *source = enterByCommand("Test Lorer");
    ASSERT_NE(source, nullptr);
    ASSERT_EQ(source->getZone(), zone(players[0], ZoneNames::TABLE));
    EXPECT_TRUE(source->isRememberedKnown());
    const int before = life(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(activateAndResolve(source, 0, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[0]), before);
}

// #3928: when the server did not do that step, a player did it by hand: unknown, while a permanent whose remembering
// ability simply was not used yet remembers nothing.
TEST_F(ObjectMemoryTest, StepNotDoneByTheServerAsItEntersIsUnknown)
{
    startGame(false, false);
    Server_Card *lorer = put(players[0], "Test Lorer");
    Server_Card *gater = put(players[0], "Test Gater");
    ASSERT_NE(lorer, nullptr);
    ASSERT_NE(gater, nullptr);
    EXPECT_FALSE(serverrules::storedMemoryCards(server.library, lorer, game).has_value());
    const auto unused = serverrules::storedMemoryCards(server.library, gater, game);
    ASSERT_TRUE(unused.has_value());
    EXPECT_TRUE(unused->isEmpty());
}
