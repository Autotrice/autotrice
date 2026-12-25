/** @file fix_3130_amplify_from_stack_test.cpp
 *  @brief #3130: an Amplify card that resolves from the stack reveals cards from hand, as one moved by hand does; it
 *         used to ask for permanents to sacrifice, as Devour does. Real card scripts, abilities that don't matter cut.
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
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/event_reveal_cards.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>
#include <memory>

extern RNG_Abstract *rng; // provided by movecard_rng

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
    void sendProtocolItem(const GameEventContainer &container) override
    {
        for (const GameEvent &event : container.event_list()) {
            if (event.HasExtension(Event_PromptRequest::ext)) {
                prompts.append(event.GetExtension(Event_PromptRequest::ext).prompt());
            }
            if (event.HasExtension(Event_RevealCards::ext)) {
                reveals.append(event.GetExtension(Event_RevealCards::ext));
            }
        }
    }
    QList<ServerInfo_Prompt> prompts; ///< the questions this player's client was sent
    QList<Event_RevealCards> reveals; ///< the reveals this player's client was sent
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
    {"crawler", "Name:Canopy Crawler\nManaCost:3 G\nTypes:Creature Beast\nPT:2/2\nK:Amplify:1\n"
                "A:AB$ Pump | Cost$ T | ValidTgts$ Creature | NumAtt$ +X | NumDef$ +X | SpellDescription$ Pump.\n"
                "SVar:X:Count$CardCounters.P1P1\n"},
    {"kilnmouth", "Name:Kilnmouth Dragon\nManaCost:5 R R\nTypes:Creature Dragon\nPT:5/5\nK:Amplify:3\nK:Flying\n"
                  "A:AB$ DealDamage | Cost$ T | ValidTgts$ Any | NumDmg$ X | SpellDescription$ Damage.\n"
                  "SVar:X:Count$CardCounters.P1P1\n"},
    {"elder", "Name:Thunder-Thrash Elder\nManaCost:2 R\nTypes:Creature Lizard Warrior\nPT:1/1\nK:Devour:3\n"},
    {"clone", "Name:Clone\nManaCost:3 U\nTypes:Creature Shapeshifter\nPT:0/0\n"
              "K:ETBReplacement:Copy:DBCopy:Optional\nSVar:DBCopy:DB$ Clone | Choices$ Creature.Other\n"},
    {"tooth", "Name:Test Nail\nManaCost:5 G G\nTypes:Sorcery\n" // Tooth and Nail's second mode
              "A:SP$ ChangeZone | Origin$ Hand | Destination$ Battlefield | ChangeType$ Creature | ChangeNum$ 2 | "
              "SpellDescription$ Put up to two creature cards from your hand onto the battlefield.\n"},
    {"adaptation", "Name:Arcane Adaptation\nManaCost:2 U\nTypes:Enchantment\n"
                   "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AffectedZone$ All | AddType$ ChosenType\n"},
    {"conspiracy", "Name:Conspiracy\nManaCost:3 B B\nTypes:Enchantment\n"
                   "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AffectedZone$ All | AddType$ ChosenType | "
                   "RemoveCreatureTypes$ True\n"},
    {"scales", "Name:Hardened Scales\nManaCost:G\nTypes:Enchantment\n"
               "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidCard$ Creature.YouCtrl+inZoneBattlefield | "
               "ValidCounterType$ P1P1 | ReplaceWith$ AddOneMoreCounters\n"
               "SVar:AddOneMoreCounters:DB$ ReplaceCounter | ValidCounterType$ P1P1 | ChooseCounter$ True | Amount$ X\n"
               "SVar:X:ReplaceCount$CounterNum/Plus.1\n"},
    {"uncertain", "Name:Test Uncertain Type\nManaCost:2 U\nTypes:Enchantment\n"
                  "S:Mode$ Continuous | Affected$ Creature | AddType$ Artifact | CheckSVar$ Bogus | "
                  "SVarCompare$ GE1\nSVar:Bogus:Count$BogusUnsupported\n"},
    {"maskwood", "Name:Maskwood Nexus\nManaCost:4\nTypes:Artifact\n"
                 "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AffectedZone$ All | AddAllCreatureTypes$ True\n"},
    {"chanter", "Name:Dune Chanter\nManaCost:2 G\nTypes:Creature Plant Druid\nPT:2/3\n"
                "S:Mode$ Continuous | Affected$ Land.YouCtrl | AffectedZone$ All | AddType$ Desert\n"},
    {"urborg", "Name:Urborg, Tomb of Yawgmoth\nManaCost:no cost\nTypes:Legendary Land\n"
               "S:Mode$ Continuous | Affected$ Land | AddType$ Swamp\n"},
    {"authority", "Name:Authority of the Consuls\nManaCost:W\nTypes:Enchantment\n"
                  "R:Event$ Moved | ValidCard$ Creature.OppCtrl | Destination$ Battlefield | ReplaceWith$ ETBTapped | "
                  "ReplacementResult$ Updated | ActiveZones$ Battlefield\n"
                  "SVar:ETBTapped:DB$ Tap | ETB$ True | Defined$ ReplacedCard\n"},
    {"beast", "Name:Test Beast\nManaCost:1 G\nTypes:Creature Beast\nPT:2/2\n"},
    {"soldier", "Name:Test Soldier\nManaCost:1 W\nTypes:Creature Soldier\nPT:1/1\n"},
    {"shifter", "Name:Test Shifter\nManaCost:1\nTypes:Creature Shapeshifter\nPT:1/1\nK:Changeling\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Canopy Crawler", "Canopy Crawler", "Kilnmouth Dragon", "Thunder-Thrash Elder", "Clone", "Test Nail",
          "Arcane Adaptation", "Conspiracy", "Hardened Scales", "Test Uncertain Type", "Dune Chanter", "Maskwood Nexus",
          "Urborg, Tomb of Yawgmoth", "Authority of the Consuls", "Test Beast", "Test Beast", "Test Shifter"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Test Soldier", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class AmplifyStackTest : public ::testing::Test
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
    }

    void startAgain()
    {
        delete game;
        game = nullptr;
        startGame();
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

    Response::ResponseCode resolve(Server_Player *player, Server_Card *spell)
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

    static Server_Card *named(Server_Player *player, const char *zoneName, const QString &name)
    {
        for (Server_Card *card : zone(player, zoneName)->getCards()) {
            if (card->getName() == name) {
                return card;
            }
        }
        return nullptr;
    }

    static int count(Server_Player *player, const char *zoneName)
    {
        return int(zone(player, zoneName)->getCards().size());
    }

    /// What the last send() told the players to do by hand.
    std::string refusals() const
    {
        QStringList reasons;
        for (const auto *item : last->getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                reasons.append(QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason()));
            }
        }
        return reasons.join("; ").toStdString();
    }

    /// The number of the open question's option called @p name.
    unsigned optionOf(const QString &name) const
    {
        const PendingResolve *pending = game->getPendingResolve();
        for (int i = 0; pending && i < pending->spec.options.size(); ++i) {
            if (pending->spec.options[i].label == name) {
                return unsigned(i);
            }
        }
        ADD_FAILURE() << "no option " << name.toStdString();
        return 0;
    }

    /// The open question offers exactly @p names, all of them hand cards of @p player.
    void expectRevealOffer(Server_Player *player, QStringList names) const
    {
        const PendingResolve *pending = game->getPendingResolve();
        ASSERT_NE(pending, nullptr);
        EXPECT_TRUE(pending->spec.text.startsWith("Reveal any number")) << pending->spec.text.toStdString();
        EXPECT_EQ(pending->spec.min, 0);
        QStringList offered;
        for (const PromptOption &option : pending->spec.options) {
            offered.append(option.label);
            EXPECT_EQ(option.zoneName, QString(ZoneNames::HAND));
            EXPECT_EQ(option.playerId, player->getPlayerId());
        }
        offered.sort();
        names.sort();
        EXPECT_EQ(offered.join(", "), names.join(", "));
    }
};

int p1p1(const Server_Card *card)
{
    if (!card) {
        ADD_FAILURE() << "the card is not there";
        return -1;
    }
    return card->getCounter(const_cast<Server_Card *>(card)->counterIdForType(QStringLiteral("+1/+1")));
}

/// Moves the first card called @p name from the library to the hand.
Server_Card *toHand(Server_Player *player, const QString &name)
{
    const QList<Server_Card *> deck = player->getZones().value(ZoneNames::DECK)->getCards();
    for (int i = 0; i < deck.size(); ++i) {
        if (deck[i]->getName() == name) {
            const QList<Server_Card *> before = player->getZones().value(ZoneNames::HAND)->getCards();
            CardToMove cardMove;
            cardMove.set_card_id(i);
            GameEventStorage ges;
            EXPECT_EQ(player->moveCard(ges, player->getZones().value(ZoneNames::DECK), {&cardMove},
                                       player->getZones().value(ZoneNames::HAND), 0, 0),
                      Response::RespOk);
            for (Server_Card *moved : player->getZones().value(ZoneNames::HAND)->getCards()) {
                if (!before.contains(moved)) {
                    return moved;
                }
            }
        }
    }
    return nullptr;
}

/// How the card gets onto the battlefield, and which of the two cards it could reveal it does.
struct Case
{
    bool fromStack;
    int revealed;
};

class AmplifyBothWays : public AmplifyStackTest, public ::testing::WithParamInterface<Case>
{
};

TEST_P(AmplifyBothWays, RevealsFromHandSacrificesNothingAndOneUndoTakesItBack)
{
    const auto [fromStack, revealed] = GetParam();
    // Permanents: a Beast and a Soldier, which the old question offered to sacrifice.
    ASSERT_NE(move(players[0], toHand(players[0], "Test Beast"), ZoneNames::TABLE), nullptr);
    ASSERT_NE(move(players[0], toHand(players[0], "Test Soldier"), ZoneNames::TABLE), nullptr);
    Server_Card *crawler = toHand(players[0], "Canopy Crawler");
    toHand(players[0], "Test Beast");
    toHand(players[0], "Test Shifter");
    toHand(players[0], "Test Soldier");
    const int handAfter = count(players[0], ZoneNames::HAND) - 1;
    const int graveBefore = count(players[0], ZoneNames::GRAVE);

    if (fromStack) {
        Server_Card *spell = move(players[0], crawler, ZoneNames::STACK);
        ASSERT_NE(spell, nullptr);
        ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
        EXPECT_NE(named(players[0], ZoneNames::STACK, "Canopy Crawler"), nullptr); // it waits for the answer
    } else {
        ASSERT_NE(move(players[0], crawler, ZoneNames::TABLE), nullptr);
    }
    expectRevealOffer(players[0], {"Test Beast", "Test Shifter"});
    if (revealed == 0) {
        ASSERT_EQ(answer(players[0], {}), Response::RespOk);
    } else if (revealed == 1) {
        ASSERT_EQ(answer(players[0], {optionOf("Test Shifter")}), Response::RespOk);
    } else {
        ASSERT_EQ(answer(players[0], {0, 1}), Response::RespOk);
    }
    last->sendToGame(game);

    EXPECT_EQ(game->getPendingResolve(), nullptr);
    Server_Card *entered = named(players[0], ZoneNames::TABLE, "Canopy Crawler");
    ASSERT_NE(entered, nullptr);
    EXPECT_EQ(p1p1(entered), revealed);
    EXPECT_EQ(entered->getPT(), QString("%1/%1").arg(2 + revealed));
    EXPECT_EQ(count(players[0], ZoneNames::TABLE), 3);
    EXPECT_EQ(count(players[0], ZoneNames::HAND), handAfter); // revealed, not moved
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE), graveBefore);
    // Everyone sees the revealed cards, and only those.
    ASSERT_EQ(uis[1]->reveals.size(), revealed ? 1 : 0);
    if (revealed) {
        const Event_RevealCards &shown = uis[1]->reveals[0];
        EXPECT_EQ(shown.zone_name(), ZoneNames::HAND);
        ASSERT_EQ(shown.cards_size(), revealed);
        if (revealed == 1) {
            EXPECT_EQ(shown.cards(0).name(), "Test Shifter");
        }
    }

    if (fromStack || revealed) {
        ASSERT_EQ(undo(players[0]), Response::RespOk);
    }
    EXPECT_FALSE(game->hasResolveHistory()); // one undo
    EXPECT_EQ(count(players[0], ZoneNames::HAND), handAfter);
    if (fromStack) {
        EXPECT_NE(named(players[0], ZoneNames::STACK, "Canopy Crawler"), nullptr);
        EXPECT_EQ(count(players[0], ZoneNames::TABLE), 2);
    } else {
        EXPECT_EQ(p1p1(named(players[0], ZoneNames::TABLE, "Canopy Crawler")), 0);
        EXPECT_EQ(count(players[0], ZoneNames::TABLE), 3);
    }
}

INSTANTIATE_TEST_SUITE_P(
    StackAndHand,
    AmplifyBothWays,
    ::testing::Values(Case{true, 0}, Case{true, 1}, Case{true, 2}, Case{false, 0}, Case{false, 1}, Case{false, 2}),
    [](const auto &info) {
        return std::string(info.param.fromStack ? "Resolved" : "MovedByHand") + "Reveals" +
               std::to_string(info.param.revealed);
    });

TEST_F(AmplifyStackTest, AmplifyThreeGivesThreeCountersForEachCard)
{
    Server_Card *spell = move(players[0], toHand(players[0], "Kilnmouth Dragon"), ZoneNames::STACK);
    toHand(players[0], "Test Shifter");
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    expectRevealOffer(players[0], {"Test Shifter"});
    ASSERT_EQ(answer(players[0], {0}), Response::RespOk);
    EXPECT_EQ(p1p1(named(players[0], ZoneNames::TABLE, "Kilnmouth Dragon")), 3);
}

TEST_F(AmplifyStackTest, NothingToRevealAsksNothing)
{
    ASSERT_NE(move(players[0], toHand(players[0], "Test Beast"), ZoneNames::TABLE), nullptr);
    Server_Card *spell = move(players[0], toHand(players[0], "Canopy Crawler"), ZoneNames::STACK);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(p1p1(named(players[0], ZoneNames::TABLE, "Canopy Crawler")), 0);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE), 2);
}

/// How many cards in the hand match is hidden: only the player who reveals them is told.
TEST_F(AmplifyStackTest, TheOtherPlayerIsNotToldHowManyCardsMatch)
{
    Server_Card *spell = move(players[0], toHand(players[0], "Canopy Crawler"), ZoneNames::STACK);
    toHand(players[0], "Test Beast");
    toHand(players[0], "Test Beast");
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    last->sendToGame(game);
    ASSERT_EQ(uis[0]->prompts.size(), 1);
    EXPECT_EQ(uis[0]->prompts[0].max(), 2u);
    ASSERT_EQ(uis[1]->prompts.size(), 1);
    EXPECT_FALSE(uis[1]->prompts[0].has_max());
    EXPECT_FALSE(uis[1]->prompts[0].has_total());
    EXPECT_EQ(uis[1]->prompts[0].options_size(), 0);
}

/// CR 702.38a: a card entering at the same time can't be revealed; one that stays can be revealed for both.
TEST_F(AmplifyStackTest, CardsEnteringTogetherDoNotRevealEachOther)
{
    Server_Card *spell = move(players[0], toHand(players[0], "Test Nail"), ZoneNames::STACK);
    toHand(players[0], "Canopy Crawler");
    toHand(players[0], "Canopy Crawler");
    toHand(players[0], "Test Beast");
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    QList<unsigned> crawlers;
    for (int i = 0; i < game->getPendingResolve()->spec.options.size(); ++i) {
        if (game->getPendingResolve()->spec.options[i].label == "Canopy Crawler") {
            crawlers.append(unsigned(i));
        }
    }
    ASSERT_EQ(crawlers.size(), 2);
    ASSERT_EQ(answer(players[0], {crawlers[0], crawlers[1]}), Response::RespOk);
    for (int i = 0; i < 2; ++i) {
        expectRevealOffer(players[0], {"Test Beast"});
        ASSERT_EQ(answer(players[0], {0}), Response::RespOk);
    }
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    ASSERT_EQ(count(players[0], ZoneNames::TABLE), 2);
    for (const Server_Card *card : zone(players[0], ZoneNames::TABLE)->getCards()) {
        EXPECT_EQ(p1p1(card), 1);
    }
    EXPECT_NE(named(players[0], ZoneNames::HAND, "Test Beast"), nullptr);
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    EXPECT_FALSE(game->hasResolveHistory()); // one undo
    EXPECT_EQ(count(players[0], ZoneNames::TABLE), 0);
    EXPECT_NE(named(players[0], ZoneNames::HAND, "Canopy Crawler"), nullptr);
}

/// Type lines that work in every zone (AffectedZone$ All) aren't read for a card about to enter, so its creature types
/// are not known and the player is told. After a move by hand they are read, and the question is asked.
TEST_F(AmplifyStackTest, ATypeGivenInEveryZoneLeavesItToThePlayerWithANotice)
{
    for (const char *changer : {"Arcane Adaptation", "Conspiracy", "Maskwood Nexus"}) {
        for (const bool fromStack : {true, false}) {
            SCOPED_TRACE(std::string(changer) + (fromStack ? ", from the stack" : ", by hand"));
            startAgain();
            Server_Card *holder = move(players[0], toHand(players[0], changer), ZoneNames::TABLE);
            ASSERT_NE(holder, nullptr);
            holder->setChosenType("Zombie");
            Server_Card *crawler = toHand(players[0], "Canopy Crawler");
            toHand(players[0], "Test Soldier");
            Server_Card *moved = move(players[0], crawler, fromStack ? ZoneNames::STACK : ZoneNames::TABLE);
            if (!fromStack) {
                expectRevealOffer(players[0], {"Test Soldier"});
                continue;
            }
            ASSERT_EQ(resolve(players[0], moved), Response::RespOk);
            EXPECT_EQ(game->getPendingResolve(), nullptr);
            EXPECT_EQ(refusals(), "amplifies by hand: its creature types are not known");
            EXPECT_EQ(p1p1(named(players[0], ZoneNames::TABLE, "Canopy Crawler")), 0);
        }
    }
}

/// Another player's Conspiracy doesn't touch the creature, so the question is asked as usual.
TEST_F(AmplifyStackTest, AnotherPlayersTypeLineDoesNotMatter)
{
    Server_Card *holder = move(players[1], toHand(players[1], "Conspiracy"), ZoneNames::TABLE);
    ASSERT_NE(holder, nullptr);
    holder->setChosenType("Zombie");
    Server_Card *spell = move(players[0], toHand(players[0], "Canopy Crawler"), ZoneNames::STACK);
    toHand(players[0], "Test Beast");
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    expectRevealOffer(players[0], {"Test Beast"});
}

/// A line that works in every zone but only for lands (Dune Chanter) can't change the creature's types.
TEST_F(AmplifyStackTest, ATypeLineForLandsDoesNotMatter)
{
    ASSERT_NE(move(players[0], toHand(players[0], "Dune Chanter"), ZoneNames::TABLE), nullptr);
    Server_Card *spell = move(players[0], toHand(players[0], "Canopy Crawler"), ZoneNames::STACK);
    toHand(players[0], "Test Beast");
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    expectRevealOffer(players[0], {"Test Beast"});
}

/// Only Amplify is left to the player: what enters tapped still does by itself on such a board.
TEST_F(AmplifyStackTest, EntersTappedStaysAutomaticWithTypeLines)
{
    for (const bool fromStack : {true, false}) {
        for (const char *creature : {"Test Beast", "Canopy Crawler"}) {
            SCOPED_TRACE(std::string(creature) + (fromStack ? ", from the stack" : ", by hand"));
            startAgain();
            ASSERT_NE(move(players[0], toHand(players[0], "Urborg, Tomb of Yawgmoth"), ZoneNames::TABLE), nullptr);
            Server_Card *holder = move(players[0], toHand(players[0], "Arcane Adaptation"), ZoneNames::TABLE);
            ASSERT_NE(holder, nullptr);
            holder->setChosenType("Zombie");
            ASSERT_NE(move(players[1], toHand(players[1], "Authority of the Consuls"), ZoneNames::TABLE), nullptr);
            Server_Card *card =
                move(players[0], toHand(players[0], creature), fromStack ? ZoneNames::STACK : ZoneNames::TABLE);
            if (fromStack) {
                ASSERT_EQ(resolve(players[0], card), Response::RespOk);
            }
            EXPECT_EQ(game->getPendingResolve(), nullptr); // nothing else is in the hand
            Server_Card *entered = named(players[0], ZoneNames::TABLE, creature);
            ASSERT_NE(entered, nullptr);
            EXPECT_TRUE(entered->getTapped());
            EXPECT_EQ(refusals().find("tapped"), std::string::npos) << refusals();
        }
    }
}

TEST_F(AmplifyStackTest, CounterReplacementsApply)
{
    ASSERT_NE(move(players[0], toHand(players[0], "Hardened Scales"), ZoneNames::TABLE), nullptr);
    Server_Card *spell = move(players[0], toHand(players[0], "Canopy Crawler"), ZoneNames::STACK);
    toHand(players[0], "Test Beast");
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    expectRevealOffer(players[0], {"Test Beast"});
    ASSERT_EQ(answer(players[0], {0}), Response::RespOk);
    EXPECT_EQ(p1p1(named(players[0], ZoneNames::TABLE, "Canopy Crawler")), 2);
}

/// When the server can't tell its creature types, it enters and Amplify is left to the player, who is told.
TEST_F(AmplifyStackTest, UnknownCreatureTypesLeaveItToThePlayerWithANotice)
{
    ASSERT_NE(move(players[0], toHand(players[0], "Test Uncertain Type"), ZoneNames::TABLE), nullptr);
    Server_Card *spell = move(players[0], toHand(players[0], "Canopy Crawler"), ZoneNames::STACK);
    toHand(players[0], "Test Beast");
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(p1p1(named(players[0], ZoneNames::TABLE, "Canopy Crawler")), 0);
    EXPECT_EQ(refusals(), "amplifies by hand: its creature types are not known");
}

/// A Clone that becomes a copy as it enters amplifies with the copied creature types.
TEST_F(AmplifyStackTest, ACloneOfAnAmplifyCardUsesTheCopiedTypes)
{
    ASSERT_NE(move(players[1], toHand(players[1], "Canopy Crawler"), ZoneNames::TABLE), nullptr);
    Server_Card *spell = move(players[0], toHand(players[0], "Clone"), ZoneNames::STACK);
    toHand(players[0], "Test Beast");
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answer(players[0], {optionOf("Canopy Crawler")}), Response::RespOk);
    expectRevealOffer(players[0], {"Test Beast"});
    ASSERT_EQ(answer(players[0], {0}), Response::RespOk);
    ASSERT_EQ(count(players[0], ZoneNames::TABLE), 1);
    EXPECT_EQ(p1p1(zone(players[0], ZoneNames::TABLE)->getCards()[0]), 1);
}

TEST_F(AmplifyStackTest, DevourStillSacrificesPermanents)
{
    ASSERT_NE(move(players[0], toHand(players[0], "Test Beast"), ZoneNames::TABLE), nullptr);
    Server_Card *spell = move(players[0], toHand(players[0], "Thunder-Thrash Elder"), ZoneNames::STACK);
    toHand(players[0], "Test Shifter"); // shares a type, but Devour doesn't look at the hand
    const int graveBefore = count(players[0], ZoneNames::GRAVE);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(game->getPendingResolve()->spec.options.size(), 1);
    EXPECT_EQ(game->getPendingResolve()->spec.options[0].zoneName, QString(ZoneNames::TABLE));
    EXPECT_FALSE(game->getPendingResolve()->spec.hidesAmounts);
    ASSERT_EQ(answer(players[0], {0}), Response::RespOk);
    EXPECT_EQ(p1p1(named(players[0], ZoneNames::TABLE, "Thunder-Thrash Elder")), 3);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE), graveBefore + 1);
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    EXPECT_NE(named(players[0], ZoneNames::TABLE, "Test Beast"), nullptr);
    EXPECT_NE(named(players[0], ZoneNames::STACK, "Thunder-Thrash Elder"), nullptr);
}

} // namespace
