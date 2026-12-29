/** @file t8_499_cumulative_upkeep_paid_or_not_paid_test.cpp
 *  @brief t8-499: the PayCumulativeUpkeep trigger. The expanded `K:Cumulative upkeep` link raises it once its unless
 *         answer is known, with Paid$ True or False, the source's last-known facts and AGE counters (also after a
 *         declined upkeep sacrificed it). Scripts are made-up cards in Forge syntax.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_mana.h"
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
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/trigger_spec.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// The server code's RNG entry point. Grouped movecard tests share movecard_rng.cpp; a standard test defines it here.
RNG_Abstract *rng = nullptr;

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

// The keeper reads its AGE counters through the trigger record while it is still on the battlefield; the heart reads
// them after a declined upkeep sacrificed it (last-known information); the searcher binds X (the AGE counters) into a
// cmcEQX search.
const char *kScripts[][2] = {
    {"keeper", "Name:Test Fee Keeper\nManaCost:1 B\nTypes:Creature Zombie\nPT:3/5\nK:Cumulative upkeep:1\n"
               "T:Mode$ PayCumulativeUpkeep | ValidCard$ Card.Self | Paid$ True | Execute$ TrigPump\n"
               "SVar:TrigPump:DB$ Pump | Defined$ Self | NumAtt$ +X\n"
               "SVar:X:TriggeredCard$CardCounters.AGE\n"},
    {"heart", "Name:Test Fee Heart\nManaCost:2 R\nTypes:Enchantment\nK:Cumulative upkeep:2\n"
              "T:Mode$ PayCumulativeUpkeep | ValidCard$ Card.Self | Paid$ False | Execute$ TrigGain\n"
              "SVar:TrigGain:DB$ GainLife | Defined$ You | LifeAmount$ X\n"
              "SVar:X:TriggeredCard$CardCounters.AGE/Twice\n"},
    {"searcher", "Name:Test Fee Search\nManaCost:4 G\nTypes:Enchantment\nK:Cumulative upkeep:1\n"
                 "T:Mode$ PayCumulativeUpkeep | ValidCard$ Card.Self | Paid$ True | Execute$ TrigSearch\n"
                 "SVar:TrigSearch:DB$ ChangeZone | ChangeType$ Creature.cmcEQX | ChangeNum$ 1 | Origin$ Library | "
                 "Destination$ Hand | Shuffle$ False\n"
                 "SVar:X:Count$CardCounters.AGE\n"},
    {"dream", "Name:Test Fee Dream\nManaCost:2 U\nTypes:Enchantment\n"
              "S:Mode$ Continuous | Affected$ Creature.Black | AddKeyword$ Cumulative upkeep:1 | Description$ Test\n"},
    {"cheap", "Name:Test Cheap Fee\nManaCost:B\nTypes:Creature Rat\nPT:1/1\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Fee Keeper", "Test Fee Heart", "Test Fee Search", "Test Fee Dream", "Test Cheap Fee"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class PayCumulativeUpkeepTest : public ::testing::Test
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
                if (cards[index]->getName() != name || qstrcmp(from, to) == 0) {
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
        passAsJudge(command, ges);
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode resolveCmd(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ResolveCard::ext);
        cmd->set_card_id(card->getId());
        return send(player, command);
    }

    Response::ResponseCode phaseCmd(Server_Player *player, int newPhase)
    {
        GameCommand command;
        command.MutableExtension(Command_SetActivePhase::ext)->set_phase(newPhase);
        return send(player, command);
    }

    Response::ResponseCode nextTurnCmd(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_NextTurn::ext);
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

    /// Passes the turn round the table back to player 0 and moves to their upkeep.
    void toNextUpkeepOfPlayerZero()
    {
        for (int i = 0; i < 3; ++i) {
            ASSERT_EQ(nextTurnCmd(players[game->getActivePlayer()]), Response::RespOk);
        }
        ASSERT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
        ASSERT_EQ(phaseCmd(players[0], 1), Response::RespOk);
    }

    static int countIn(Server_Player *player, const char *zoneName, const QString &name)
    {
        int n = 0;
        for (const Server_Card *card : zone(player, zoneName)->getCards()) {
            n += card->getName() == name ? 1 : 0;
        }
        return n;
    }

    static int ageOf(const Server_Card *card)
    {
        const int id = card->counterIdForType(QStringLiteral("AGE"));
        return id >= 0 ? card->getCounter(id) : 0;
    }

    void floatMana(Server_Player *player, QChar letter, int amount)
    {
        const int id = ManaTapper::counterIdFor(player, letter);
        ASSERT_GE(id, 0);
        EXPECT_TRUE(player->getCounters().value(id)->setCount(amount));
    }

    int pool(Server_Player *player, QChar letter)
    {
        return player->getCounters().value(ManaTapper::counterIdFor(player, letter))->getCount();
    }

    /// Answers the open prompt with @p options, whatever kind it is, through the command path so the events the
    /// resumed resolve notes are offered like a client's answer would offer them.
    void answerPending(Server_Player *player, std::initializer_list<unsigned> options)
    {
        const PendingResolve *pending = game->getPendingResolve();
        ASSERT_NE(pending, nullptr);
        GameCommand command;
        auto *response = command.MutableExtension(Command_PromptResponse::ext);
        response->set_prompt_id(pending->promptId);
        for (unsigned option : options) {
            response->add_option(option);
        }
        ASSERT_EQ(send(player, command), Response::RespOk);
    }

    /// Resolves the single upkeep offer of @p permanent and answers the unless question (@p pay: option 0, else 1).
    void runUpkeep(Server_Player *player, Server_Card *permanent, bool pay)
    {
        Server_Card *upkeep = nullptr;
        for (Server_Card *offer : offers(player)) {
            if (offer->getOfferedTriggerSource() == permanent) {
                upkeep = offer;
            }
        }
        ASSERT_NE(upkeep, nullptr);
        ASSERT_EQ(resolveCmd(player, upkeep), Response::RespOk);
        ASSERT_NE(game->getPendingResolve(), nullptr);
        ASSERT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::UnlessPay);
        answerPending(player, {pay ? 0u : 1u});
    }
};

TEST(PayCumulativeUpkeepSupport, ReadsPaidAndRefusesWhatItCannotJudge)
{
    const auto specOf = [](const char *line) {
        return rules::TriggerSpec::parse(rules::ScriptAbility::parse(QString::fromLatin1(line)));
    };
    rules::TriggerSpec paid = specOf("Mode$ PayCumulativeUpkeep | ValidCard$ Card.Self | Paid$ True | Execute$ X");
    EXPECT_TRUE(paid.supported()) << paid.unsupported.join(",").toStdString();
    EXPECT_EQ(paid.event, rules::TriggerSpec::Event::PayCumulativeUpkeep);
    EXPECT_EQ(paid.paid, rules::TriggerSpec::PaidFilter::Paid);
    rules::TriggerSpec declined = specOf("Mode$ PayCumulativeUpkeep | ValidCard$ Card.Self | Paid$ False | Execute$ X");
    EXPECT_TRUE(declined.supported()) << declined.unsupported.join(",").toStdString();
    EXPECT_EQ(declined.paid, rules::TriggerSpec::PaidFilter::NotPaid);
    // A Paid$ the server cannot judge, and a parameter the mode does not read, stay manual with their own reason.
    rules::TriggerSpec odd = specOf("Mode$ PayCumulativeUpkeep | ValidCard$ Card.Self | Paid$ Maybe | Execute$ X");
    EXPECT_FALSE(odd.supported());
    EXPECT_TRUE(odd.unsupported.contains(QStringLiteral("trigger-param:PayCumulativeUpkeep.Paid")));
    rules::TriggerSpec extra = specOf("Mode$ PayCumulativeUpkeep | ValidCard$ Card.Self | Paid$ True | Bogus$ 1");
    EXPECT_FALSE(extra.supported());
    EXPECT_TRUE(extra.unsupported.contains(QStringLiteral("trigger-param:PayCumulativeUpkeep.Bogus")));
    // The expanded upkeep link carries the marker the server raises the event for.
    {
        const rules::CardScript script = rules::CardScript::parse(QString::fromLatin1(kScripts[0][1]));
        const rules::ScriptAbility put =
            rules::ScriptAbility::parse(script.faces[0].svars.value(QStringLiteral("CumUpkeepTrig")));
        const rules::ScriptAbility pay =
            rules::ScriptAbility::parse(script.faces[0].svars.value(put.param(QStringLiteral("SubAbility"))));
        EXPECT_EQ(pay.api, QStringLiteral("Sacrifice"));
        EXPECT_TRUE(pay.has(QStringLiteral("CumulativeUpkeep")));
    }
    // The three made-up cards' T: lines and Execute$ chains are fully supported.
    for (const int index : {0, 1, 2}) {
        const rules::FaceSupport support =
            rules::checkSupport(rules::CardScript::parse(QString::fromLatin1(kScripts[index][1])).faces[0]);
        for (const rules::AbilitySupport &ability : support.abilities) {
            EXPECT_TRUE(ability.reasons.isEmpty())
                << kScripts[index][0] << ": " << ability.reasons.join(",").toStdString();
        }
    }
}

TEST_F(PayCumulativeUpkeepTest, PayingFiresPaidTrueAndTheAgeCountersAreRead)
{
    startGame();
    Server_Card *keeper = place(players[0], "Test Fee Keeper", ZoneNames::TABLE);
    ASSERT_NE(keeper, nullptr);
    ASSERT_EQ(phaseCmd(players[0], 1), Response::RespOk);
    floatMana(players[0], 'B', 2);
    runUpkeep(players[0], keeper, true);
    EXPECT_EQ(ageOf(keeper), 1);
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().contains(keeper));

    // The paid upkeep offered its own trigger, and resolving it pumps by the AGE counters (one) read from the record.
    Server_Card *paidOffer = nullptr;
    for (Server_Card *offer : offers(players[0])) {
        if (offer->getOfferedTriggerSource() == keeper) {
            paidOffer = offer;
        }
    }
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "the upkeep was paid, nothing is left to answer";
    ASSERT_NE(paidOffer, nullptr);
    ASSERT_EQ(resolveCmd(players[0], paidOffer), Response::RespOk);
    EXPECT_EQ(keeper->getPT(), QStringLiteral("4/5")) << "3/5 pumped +1/+0";
}

TEST_F(PayCumulativeUpkeepTest, DecliningFiresPaidFalseAfterTheSacrificeWithAgeCounters)
{
    startGame();
    Server_Card *heart = place(players[0], "Test Fee Heart", ZoneNames::TABLE);
    ASSERT_NE(heart, nullptr);
    ASSERT_EQ(phaseCmd(players[0], 1), Response::RespOk);
    // One age counter first (pay {2} once).
    floatMana(players[0], 'R', 2);
    runUpkeep(players[0], heart, true);
    ASSERT_EQ(ageOf(heart), 1);
    // Drain the paid-true offer (the heart has no Paid$ True trigger, so there is none).
    EXPECT_TRUE(offers(players[0]).isEmpty());

    toNextUpkeepOfPlayerZero();
    runUpkeep(players[0], heart, false);
    EXPECT_EQ(countIn(players[0], ZoneNames::GRAVE, "Test Fee Heart"), 1) << "declined: sacrificed";
    // Paid$ False reads the AGE counters as last known (2) after the sacrifice: twice 2 is 4 life.
    const int lifeBefore = players[0]->getLifeTotal();
    Server_Card *declinedOffer = nullptr;
    for (Server_Card *offer : offers(players[0])) {
        if (offer->isOfferedTrigger()) {
            declinedOffer = offer;
        }
    }
    ASSERT_NE(declinedOffer, nullptr);
    ASSERT_EQ(resolveCmd(players[0], declinedOffer), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), lifeBefore + 4);
}

TEST_F(PayCumulativeUpkeepTest, AGrantedUpkeepAgesAndSacrificesTheAffectedCreature)
{
    startGame();
    Server_Card *dream = place(players[0], "Test Fee Dream", ZoneNames::TABLE);
    Server_Card *rat = place(players[0], "Test Cheap Fee", ZoneNames::TABLE);
    ASSERT_NE(dream, nullptr);
    ASSERT_NE(rat, nullptr);
    ASSERT_EQ(phaseCmd(players[0], 1), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    floatMana(players[0], 'B', 1);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::UnlessPay);
    answerPending(players[0], {0u});
    EXPECT_EQ(ageOf(rat), 1);
    EXPECT_EQ(ageOf(dream), 0) << "the creature has the upkeep, not the enchantment";
    EXPECT_EQ(pool(players[0], 'B'), 0);

    toNextUpkeepOfPlayerZero();
    ASSERT_EQ(offers(players[0]).size(), 1);
    floatMana(players[0], 'B', 2);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answerPending(players[0], {1u});
    EXPECT_EQ(countIn(players[0], ZoneNames::GRAVE, "Test Cheap Fee"), 1) << "declined: sacrificed";
    EXPECT_EQ(countIn(players[0], ZoneNames::TABLE, "Test Fee Dream"), 1);
}

TEST_F(PayCumulativeUpkeepTest, ACostThatCannotBePaidCountsAsNotPaid)
{
    startGame();
    Server_Card *heart = place(players[0], "Test Fee Heart", ZoneNames::TABLE);
    ASSERT_NE(heart, nullptr);
    ASSERT_EQ(phaseCmd(players[0], 1), Response::RespOk);
    // No mana floating: the unless cost can't be paid, so nothing is asked and the upkeep is declined.
    Server_Card *upkeep = nullptr;
    for (Server_Card *offer : offers(players[0])) {
        if (offer->getOfferedTriggerSource() == heart) {
            upkeep = offer;
        }
    }
    ASSERT_NE(upkeep, nullptr);
    ASSERT_EQ(resolveCmd(players[0], upkeep), Response::RespOk);
    if (game->getPendingResolve()) {
        // The cost is offered even with an empty pool: a "pay" that the server can't take is asked again.
        ASSERT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::UnlessPay);
        answerPending(players[0], {0u});
        if (game->getPendingResolve()) {
            ASSERT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::UnlessPay);
            answerPending(players[0], {1u}); // decline the re-ask
        }
    }
    EXPECT_EQ(countIn(players[0], ZoneNames::GRAVE, "Test Fee Heart"), 1);
    Server_Card *declinedOffer = nullptr;
    for (Server_Card *offer : offers(players[0])) {
        if (offer->isOfferedTrigger()) {
            declinedOffer = offer;
        }
    }
    ASSERT_NE(declinedOffer, nullptr) << "an unpaid upkeep still offers Paid$ False";
    const int lifeBefore = players[0]->getLifeTotal();
    ASSERT_EQ(resolveCmd(players[0], declinedOffer), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), lifeBefore + 2) << "one age counter, twice";
}

TEST_F(PayCumulativeUpkeepTest, PayingBindsTheAgeCountersIntoTheSearchManaValue)
{
    startGame();
    Server_Card *searcher = place(players[0], "Test Fee Search", ZoneNames::TABLE);
    ASSERT_NE(searcher, nullptr);
    ASSERT_EQ(phaseCmd(players[0], 1), Response::RespOk);
    floatMana(players[0], 'G', 1);
    runUpkeep(players[0], searcher, true);
    ASSERT_EQ(ageOf(searcher), 1);

    Server_Card *paidOffer = nullptr;
    for (Server_Card *offer : offers(players[0])) {
        if (offer->getOfferedTriggerSource() == searcher) {
            paidOffer = offer;
        }
    }
    ASSERT_NE(paidOffer, nullptr);
    ASSERT_EQ(resolveCmd(players[0], paidOffer), Response::RespOk);
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr);
    ASSERT_EQ(pending->spec.kind, PromptSpec::PickCards);
    // X is the single AGE counter, so only the mana value 1 creature is offered (Test Fee Keeper is 2, the rest more).
    ASSERT_EQ(pending->spec.options.size(), 1);
    EXPECT_TRUE(pending->spec.options[0].label.contains(QStringLiteral("Test Cheap Fee")))
        << pending->spec.options[0].label.toStdString();
}

} // namespace
