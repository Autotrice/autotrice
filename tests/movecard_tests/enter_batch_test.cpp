/** @file enter_batch_test.cpp
 *  @brief S4-1: cards entering the battlefield together are one batch. None of them changes how another enters
 *         (CR 614.12), none can be copied or devoured by another, their enters triggers see the statics and counters
 *         they entered with (CR 603.6), and one undo takes the whole batch back. Scripts are made-up cards.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <algorithm>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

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
    {"raise", "Name:Test Raise\nManaCost:B\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Graveyard | Destination$ "
              "Battlefield | TargetMin$ 1 | TargetMax$ 3 | ValidTgts$ Creature,Land\n"},
    {"raisecounter", "Name:Test Raise Counter\nManaCost:B\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Graveyard | "
                     "Destination$ Battlefield | WithCountersType$ P1P1 | WithCountersAmount$ 1 | TargetMin$ 1 | "
                     "TargetMax$ 3 | ValidTgts$ Creature\n"},
    {"claim", "Name:Test Claim\nManaCost:G\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Library | Destination$ "
              "Battlefield | ChangeType$ Hydra | ChangeNum$ 2\n"},
    {"crowd", "Name:Test Crowd\nManaCost:G\nTypes:Creature Hydra\nPT:1/1\nK:etbCounter:P1P1:X\n"
              "SVar:X:Count$Valid Creature\n"},
    {"fixed", "Name:Test Fixed\nManaCost:2\nTypes:Creature Golem\nPT:2/2\nK:etbCounter:P1P1:2\n"},
    {"scales", "Name:Test Scales\nManaCost:2 G\nTypes:Creature Elf\nPT:2/2\n"
               "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidCard$ Creature.YouCtrl+inZoneBattlefield | "
               "ValidCounterType$ P1P1 | ReplaceWith$ AddOneMoreCounters | Description$ one more\n"
               "SVar:AddOneMoreCounters:DB$ ReplaceCounter | ValidCounterType$ P1P1 | ChooseCounter$ True | Amount$ X\n"
               "SVar:X:ReplaceCount$CounterNum/Plus.1\n"},
    {"banner", "Name:Test Banner\nManaCost:2\nTypes:Creature Shapeshifter\nPT:2/1\n"
               "K:ETBReplacement:Other:AddExtraCounter:Mandatory:Battlefield:Creature.Other+YouCtrl\n"
               "SVar:AddExtraCounter:DB$ PutCounter | ETB$ True | Defined$ ReplacedCard | CounterType$ P1P1 | "
               "CounterNum$ 1\n"},
    {"anthem", "Name:Test Anthem\nManaCost:2\nTypes:Creature Soldier\nPT:1/1\n"
               "S:Mode$ Continuous | Affected$ Creature.Other+YouCtrl | AddPower$ 2 | AddToughness$ 2\n"},
    {"watcher", "Name:Test Watcher\nManaCost:2\nTypes:Enchantment\n"
                "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature.powerGE4 | "
                "TriggerZones$ Battlefield | Execute$ TrigGain | TriggerDescription$ big\n"
                "SVar:TrigGain:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"},
    {"clone", "Name:Test Clone\nManaCost:3 U\nTypes:Creature Shapeshifter\nPT:0/0\n"
              "K:ETBReplacement:Copy:DBCopy:Optional\nSVar:DBCopy:DB$ Clone | Choices$ Creature.Other\n"},
    {"devourer", "Name:Test Devourer\nManaCost:3 R\nTypes:Creature Dragon\nPT:1/1\nK:Devour:2\n"},
    {"shock",
     "Name:Test Shock\nManaCost:no cost\nTypes:Land Island Swamp\n"
     "R:Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplaceWith$ DBTap | ReplacementResult$ "
     "Updated | Description$ As CARDNAME enters, you may pay 2 life. If you don't, it enters tapped.\n"
     "SVar:DBTap:DB$ Tap | ETB$ True | Defined$ Self | UnlessCost$ PayLife<2> | UnlessPayer$ You\n"},
    {"ooze", "Name:Test Ooze Maker\nManaCost:G\nTypes:Sorcery\nA:SP$ Token | TokenScript$ g_1_1_testooze | "
             "TokenAmount$ 1\n"},
    {"ghost",
     "Name:Test Ghost\nManaCost:2\nTypes:Creature Spirit\nPT:1/1\nK:Unearth:0\nK:etbCounter:P1P1:X\n"
     "SVar:X:Count$Valid Creature\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigGain | "
     "TriggerDescription$ enters\nSVar:TrigGain:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"},
    {"herald", "Name:Test Herald\nManaCost:2\nTypes:Creature Golem\nPT:1/1\nK:etbCounter:P1P1:3\n"
               "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ "
               "TrigGain | TriggerDescription$ enters\nSVar:TrigGain:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"},
    {"mirror", "Name:Test Mirror\nManaCost:U\nTypes:Sorcery\nA:SP$ CopyPermanent | ValidTgts$ Creature\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"gchef", "Name:Test Granting Chef\nManaCost:2 G\nTypes:Legendary Creature Human\nPT:1/1\n"
              "S:Mode$ Continuous | Affected$ Creature.IsCommander+YouOwn | AddReplacementEffect$ This & Other\n"
              "SVar:This:Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplaceWith$ ExtraCounter | "
              "ReplacementResult$ Updated\n"
              "SVar:Other:Event$ Moved | ValidCard$ Creature.Other+YouCtrl | ActiveZones$ Battlefield | Destination$ "
              "Battlefield | ReplaceWith$ ExtraCounter | ReplacementResult$ Updated\n"
              "SVar:ExtraCounter:DB$ PutCounter | ETB$ True | Defined$ ReplacedCard | CounterType$ P1P1\n"},
    {"humility", "Name:Test Humility\nManaCost:2 W\nTypes:Enchantment\n"
                 "S:Mode$ Continuous | Affected$ Creature | RemoveAllAbilities$ True\n"},
    {"plains", "Name:Test Plains\nManaCost:no cost\nTypes:Land Plains\n"},
};

const char *kOozeToken = "Name:Test Ooze Token\nManaCost:no cost\nColors:green\nTypes:Creature Ooze\nPT:1/1\n"
                         "K:etbCounter:P1P1:3\nOracle:\n";

std::string makeDeck()
{
    DeckList deck;
    for (const auto &script : kScripts) {
        const QString name = QString(script[1]).section('\n', 0, 0).mid(5);
        deck.addCard(name, "main");
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 14; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class EnterBatchTest : public ::testing::Test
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
        server.library.addTokenScript("g_1_1_testooze", kOozeToken);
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

    static QList<Server_Card *> cards(Server_Player *player, const char *zone)
    {
        return player->getZones().value(zone)->getCards();
    }

    /// Moves the first card called @p name from the library to @p zone.
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        const QList<Server_Card *> library = deck->getCards();
        for (int i = 0; i < library.size(); ++i) {
            if (library[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, player->getZones().value(zone), 0, 0), Response::RespOk);
                return library[i];
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Puts players[0]'s @p spellName on the stack and targets @p targets where they are.
    Server_Card *aim(const char *spellName, const QList<Server_Card *> &targets)
    {
        Server_Card *spell = put(players[0], spellName, ZoneNames::STACK);
        for (const Server_Card *target : targets) {
            Command_CreateArrow arrow;
            arrow.set_start_player_id(players[0]->getPlayerId());
            arrow.set_start_zone(ZoneNames::STACK);
            arrow.set_start_card_id(spell->getId());
            arrow.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
            arrow.set_target_zone(target->getZone()->getName().toStdString());
            arrow.set_target_card_id(target->getId());
            ResponseContainer rc(0);
            GameEventStorage ges;
            EXPECT_EQ(players[0]->cmdCreateArrow(arrow, rc, ges), Response::RespOk);
        }
        return spell;
    }

    Response::ResponseCode send(const GameCommand &command)
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        return players[0]->processGameCommand(command, rc, ges);
    }

    void resolve(const Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        ASSERT_EQ(send(command), Response::RespOk);
    }

    /// Answers the open question with the options labelled @p labels (none: decline).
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
        ASSERT_EQ(send(command), Response::RespOk);
    }

    QStringList optionLabels() const
    {
        QStringList labels;
        if (const PendingResolve *pending = game->getPendingResolve()) {
            for (const PromptOption &option : pending->spec.options) {
                labels.append(option.label);
            }
        }
        labels.sort();
        return labels;
    }

    void undo()
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        ASSERT_EQ(send(command), Response::RespOk);
    }

    static QList<Server_Card *> offers(Server_Player *player)
    {
        QList<Server_Card *> found;
        for (Server_Card *card : cards(player, ZoneNames::STACK)) {
            if (card->isOfferedTrigger()) {
                found.append(card);
            }
        }
        return found;
    }

    /// G1a: how many triggers @p player's offers stand for (identical ones from one event share a token).
    static int memberCount(Server_Player *player)
    {
        int members = 0;
        for (const Server_Card *offer : offers(player)) {
            members += offer->getOfferCount();
        }
        return members;
    }

    static int plusCounters(const Server_Card *card)
    {
        return card->getCounters().value(card->counterIdForType(QStringLiteral("P1P1")), 0);
    }

    static Server_Card *token(Server_Player *player)
    {
        for (Server_Card *card : cards(player, ZoneNames::TABLE)) {
            if (card->getDestroyOnZoneChange()) {
                return card;
            }
        }
        return nullptr;
    }
};

} // namespace

TEST_F(EnterBatchTest, TwoCreaturesEnteringTogetherDoNotCountEachOther)
{
    startGame();
    put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *first = put(players[0], "Test Crowd", ZoneNames::GRAVE);
    Server_Card *second = put(players[0], "Test Crowd", ZoneNames::GRAVE);
    resolve(aim("Test Raise", {first, second}));
    ASSERT_EQ(cards(players[0], ZoneNames::TABLE).size(), 2);
    EXPECT_EQ(plusCounters(first), 1) << "only the Bear was there before";
    EXPECT_EQ(plusCounters(second), 1) << "only the Bear was there before";
}

TEST_F(EnterBatchTest, ThreePlayersCardsEnterAsOneBatchAndOneUndoTakesItBack)
{
    startGame();
    put(players[2], "Test Watcher", ZoneNames::TABLE);
    put(players[1], "Test Anthem", ZoneNames::TABLE);
    QList<Server_Card *> crowd;
    for (Server_Player *player : players) {
        crowd.append(put(player, "Test Crowd", ZoneNames::GRAVE));
    }
    resolve(aim("Test Raise", crowd));
    for (int i = 0; i < 3; ++i) {
        EXPECT_TRUE(cards(players[i], ZoneNames::TABLE).contains(crowd[i])) << i;
        EXPECT_EQ(plusCounters(crowd[i]), 1) << i; // the Anthem only
    }
    EXPECT_EQ(offers(players[2]).size(), 1) << "players[1]'s is 1/1 with a counter and +2/+2; the others are 2/2";

    undo();
    for (int i = 0; i < 3; ++i) {
        EXPECT_EQ(cards(players[i], ZoneNames::GRAVE).count(crowd[i]), 1) << i;
        EXPECT_EQ(plusCounters(crowd[i]), 0) << i;
        EXPECT_TRUE(offers(players[i]).isEmpty()) << i;
    }
    EXPECT_FALSE(game->hasResolveHistory()) << "one step";
}

TEST_F(EnterBatchTest, ACounterLineEnteringTogetherDoesNotChangeTheOthersCounters)
{
    startGame();
    Server_Card *scales = put(players[0], "Test Scales", ZoneNames::GRAVE);
    Server_Card *fixed = put(players[0], "Test Fixed", ZoneNames::GRAVE);
    Server_Card *late = put(players[0], "Test Fixed", ZoneNames::GRAVE);
    resolve(aim("Test Raise", {fixed, scales}));
    EXPECT_EQ(plusCounters(fixed), 2) << "Scales was not there yet";
    resolve(aim("Test Raise", {late}));
    EXPECT_EQ(plusCounters(late), 3) << "now it is";
}

TEST_F(EnterBatchTest, AnEffectsOwnCountersIgnoreACounterLineEnteringTogether)
{
    startGame();
    Server_Card *scales = put(players[0], "Test Scales", ZoneNames::GRAVE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::GRAVE);
    resolve(aim("Test Raise Counter", {scales, bear}));
    EXPECT_EQ(plusCounters(bear), 1);
}

TEST_F(EnterBatchTest, TwoSearchedCreaturesDoNotCountEachOther)
{
    startGame();
    put(players[1], "Test Bear", ZoneNames::TABLE);
    resolve(aim("Test Claim", {}));
    answer({"Test Crowd", "Test Crowd"});
    const QList<Server_Card *> table = cards(players[0], ZoneNames::TABLE);
    ASSERT_EQ(table.size(), 2);
    EXPECT_EQ(plusCounters(table[0]), 1);
    EXPECT_EQ(plusCounters(table[1]), 1);
}

TEST_F(EnterBatchTest, ACloneCannotCopyWhatEntersWithItNorGetItsCounters)
{
    startGame();
    put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *banner = put(players[0], "Test Banner", ZoneNames::GRAVE);
    Server_Card *clone = put(players[0], "Test Clone", ZoneNames::GRAVE);
    resolve(aim("Test Raise", {banner, clone}));
    EXPECT_EQ(optionLabels(), QStringList{"Test Bear"});
    answer({"Test Bear"});
    EXPECT_EQ(clone->getCopyOf(), QString("Test Bear"));
    EXPECT_EQ(plusCounters(clone), 0) << "the Banner entered with it";
}

TEST_F(EnterBatchTest, ACloneWaitingForItsAnswerDoesNotChangeTheOthersEntry)
{
    startGame();
    put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *crowd = put(players[0], "Test Crowd", ZoneNames::GRAVE);
    Server_Card *clone = put(players[0], "Test Clone", ZoneNames::GRAVE);
    resolve(aim("Test Raise", {clone, crowd}));
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(optionLabels(), QStringList{"Test Bear"});
    answer({"Test Bear"});
    EXPECT_EQ(plusCounters(crowd), 1);
}

TEST_F(EnterBatchTest, ACloneEnteringWithAPayLifeLandIsAskedFirstAndTheLandAfterIt)
{
    startGame();
    put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *shock = put(players[0], "Test Shock", ZoneNames::GRAVE);
    Server_Card *clone = put(players[0], "Test Clone", ZoneNames::GRAVE);
    resolve(aim("Test Raise", {shock, clone}));
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::PickCards);
    answer({"Test Bear"});
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::UnlessPay);
    answer({"Enter tapped"});
    EXPECT_EQ(clone->getCopyOf(), QString("Test Bear"));
    EXPECT_TRUE(shock->getTapped());
}

TEST_F(EnterBatchTest, ADevourerCannotDevourWhatEntersWithIt)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *fixed = put(players[0], "Test Fixed", ZoneNames::GRAVE);
    Server_Card *devourer = put(players[0], "Test Devourer", ZoneNames::GRAVE);
    resolve(aim("Test Raise", {fixed, devourer}));
    EXPECT_EQ(optionLabels(), QStringList{"Test Bear"});
}

TEST_F(EnterBatchTest, EntersTriggersSeeTheStaticsOfWhatEnteredTogetherAndTheCounters)
{
    startGame();
    put(players[2], "Test Watcher", ZoneNames::TABLE);
    Server_Card *anthem = put(players[0], "Test Anthem", ZoneNames::GRAVE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::GRAVE);
    Server_Card *fixed = put(players[1], "Test Fixed", ZoneNames::GRAVE);
    resolve(aim("Test Raise", {anthem, bear, fixed}));
    EXPECT_EQ(memberCount(players[2]), 2) << "the Bear is 4/4 with the Anthem, Test Fixed 4/4 with its counters";
}

TEST_F(EnterBatchTest, AScriptTokenEntersWithItsCountersAndIsRememberedAsWhatItWas)
{
    startGame();
    put(players[1], "Test Watcher", ZoneNames::TABLE);
    resolve(aim("Test Ooze Maker", {}));
    Server_Card *ooze = token(players[0]);
    ASSERT_NE(ooze, nullptr);
    EXPECT_EQ(plusCounters(ooze), 3);
    EXPECT_EQ(offers(players[1]).size(), 1) << "it entered as a 4/4";

    const auto history = game->getTurnHistory();
    const bool typed = std::any_of(history->moves.begin(), history->moves.end(), [](const rules::TurnMove &move) {
        return move.facts.isToken && move.facts.typesKnown && move.facts.types.contains(QStringLiteral("Ooze"));
    });
    EXPECT_TRUE(typed) << "the turn history knows what the token was";

    undo();
    EXPECT_EQ(token(players[0]), nullptr);
    EXPECT_TRUE(offers(players[1]).isEmpty());
    for (const rules::TurnMove &move : game->getTurnHistory()->moves) {
        EXPECT_FALSE(move.facts.isToken);
    }
}

TEST_F(EnterBatchTest, ATokenWithAnEntersTriggerAndEntersCountersGetsBoth)
{
    startGame();
    put(players[1], "Test Watcher", ZoneNames::TABLE);
    resolve(aim("Test Mirror", {put(players[2], "Test Herald", ZoneNames::TABLE)}));
    Server_Card *copy = token(players[0]);
    ASSERT_NE(copy, nullptr);
    EXPECT_EQ(plusCounters(copy), 3);
    EXPECT_EQ(offers(players[0]).size(), 1) << "its own trigger";
    EXPECT_EQ(offers(players[1]).size(), 1) << "the Watcher sees a 4/4 enter";
    undo();
    EXPECT_EQ(token(players[0]), nullptr);
    EXPECT_TRUE(offers(players[0]).isEmpty());
    EXPECT_TRUE(offers(players[1]).isEmpty());
}

TEST_F(EnterBatchTest, AnUnearthedCreatureEntersWithItsCountersAndTrigger)
{
    startGame();
    put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *ghost = put(players[0], "Test Ghost", ZoneNames::GRAVE);
    GameCommand command;
    auto *cmd = command.MutableExtension(Command_ActivateAbility::ext);
    cmd->set_card_id(ghost->getId());
    cmd->set_zone(ZoneNames::GRAVE);
    cmd->set_unearth(true);
    ASSERT_EQ(send(command), Response::RespOk);
    ASSERT_TRUE(cards(players[0], ZoneNames::TABLE).contains(ghost));
    EXPECT_EQ(plusCounters(ghost), 1);
    EXPECT_EQ(offers(players[0]).size(), 1);
}

TEST_F(EnterBatchTest, AGrantorEnteringWithACommanderGrantsItNothing)
{
    startGame();
    Server_Card *chef = put(players[0], "Test Granting Chef", ZoneNames::GRAVE);
    Server_Card *commander = put(players[0], "Test Bear", ZoneNames::GRAVE);
    commander->setCommander(true);
    resolve(aim("Test Raise", {chef, commander}));
    ASSERT_EQ(cards(players[0], ZoneNames::TABLE).size(), 2);
    EXPECT_EQ(plusCounters(commander), 0) << "the grantor was not on the battlefield yet (CR 614.12)";
    EXPECT_EQ(plusCounters(chef), 0);
    undo();
    EXPECT_EQ(plusCounters(commander), 0);
}

TEST_F(EnterBatchTest, AGrantorEnteringWithACreatureLetsAnExistingCommanderGrantItNothing)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::TABLE)->setCommander(true);
    Server_Card *chef = put(players[0], "Test Granting Chef", ZoneNames::GRAVE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::GRAVE);
    resolve(aim("Test Raise", {chef, bear}));
    ASSERT_EQ(cards(players[0], ZoneNames::TABLE).size(), 3);
    EXPECT_EQ(plusCounters(bear), 0) << "the grantor was not on the battlefield yet (CR 614.12)";
}

TEST_F(EnterBatchTest, AGrantorCountsForTheNextBatchButNotForItsOwn)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::TABLE)->setCommander(true);
    Server_Card *chef = put(players[0], "Test Granting Chef", ZoneNames::GRAVE);
    Server_Card *together = put(players[0], "Test Bear", ZoneNames::GRAVE);
    Server_Card *later = put(players[0], "Test Bear", ZoneNames::GRAVE);
    resolve(aim("Test Raise", {together, chef}));
    EXPECT_EQ(plusCounters(together), 0) << "the grantor was not on the battlefield yet (CR 614.12)";
    resolve(aim("Test Raise", {later}));
    EXPECT_EQ(plusCounters(later), 1) << "now it is";
}

TEST_F(EnterBatchTest, ALandIsNotRefusedBecauseAnUnrelatedCommanderLostItsAbilities)
{
    startGame();
    put(players[0], "Test Granting Chef", ZoneNames::TABLE);
    put(players[0], "Test Bear", ZoneNames::TABLE)->setCommander(true);
    put(players[1], "Test Humility", ZoneNames::TABLE);
    Server_Card *land = put(players[0], "Test Plains", ZoneNames::GRAVE);
    resolve(aim("Test Raise", {land}));
    EXPECT_TRUE(cards(players[0], ZoneNames::TABLE).contains(land)) << "a land does not match 'Creature.Other'";
}
