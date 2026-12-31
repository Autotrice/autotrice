/** @file train_t8_796a_unless_late_marker_test.cpp
 *  @brief t8-796a: a late unless whose amount reads ChosenNumber (single chain)
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_mana.h"
#include "game/server_player.h"
#include "game/server_prompt.h"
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
#include <libcockatrice/protocol/pb/command_inc_counter.pb.h>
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
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/choose_spec.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

/// Returns the lowest number unless the test queued draws: then each call takes the next one, so a number drawn
/// twice by mistake is visible as a different value.
class QuietRng : public RNG_Abstract
{
public:
    QList<unsigned int> queued;
    unsigned int rand(int min, int) override
    {
        return queued.isEmpty() ? static_cast<unsigned int>(min) : queued.takeFirst();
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

const char *kWell =
    "Name:Well of Lost Dreams\nManaCost:4\nTypes:Artifact\n"
    "T:Mode$ LifeGained | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigStore | TriggerDescription$ "
    "Whenever you gain life, you may pay {X}, where X is less than or equal to the amount of life you gained. If you "
    "do, draw X cards.\n"
    "SVar:TrigStore:DB$ ChooseNumber | Defined$ You | Min$ 0 | Max$ Y | ListTitle$ amount of mana to pay | AILogic$ "
    "OptionalDraw | SubAbility$ DBDraw\n"
    "SVar:DBDraw:DB$ Draw | Defined$ You | NumCards$ X | UnlessCost$ X | UnlessPayer$ You | UnlessSwitched$ True\n"
    "SVar:Y:TriggerCount$LifeAmount\nSVar:X:Count$ChosenNumber\nAI:RemoveDeck:Random\n";

const char *kGalvanic =
    "Name:Galvanic Discharge\nManaCost:R\nTypes:Instant\n"
    "A:SP$ PutCounter | Defined$ You | AILogic$ PayEnergy | CounterType$ ENERGY | CounterNum$ 3 | SubAbility$ "
    "DBChooseNumber | SpellDescription$ x\n"
    "SVar:DBChooseNumber:DB$ ChooseNumber | Max$ Max | ListTitle$ amount of energy to pay | SubAbility$ "
    "DBDealDamage\n"
    "SVar:DBDealDamage:DB$ DealDamage | ValidTgts$ Creature,Planeswalker | TgtPrompt$ Select target creature or "
    "planeswalker | NumDmg$ X | UnlessCost$ PayEnergy<X> | UnlessPayer$ You | UnlessSwitched$ True | StackDescription$ "
    "CARDNAME deals that much damage to that permanent.\n"
    "SVar:Max:Count$YourCountersEnergy\nSVar:X:Count$ChosenNumber\n";

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    // Well of Lost Dreams' shape: pick a number, then pay that much mana to get the effect.
    {"study", "Name:Test Study\nManaCost:1 U\nTypes:Sorcery\n"
              "A:SP$ ChooseNumber | Defined$ You | Min$ 0 | Max$ 3 | SubAbility$ DBDraw\n"
              "SVar:DBDraw:DB$ Draw | Defined$ You | NumCards$ X | UnlessCost$ X | UnlessPayer$ You | "
              "UnlessSwitched$ True\n"
              "SVar:X:Count$ChosenNumber\n"},
    // Plunge into Darkness' shape: the amount is life.
    {"plunge", "Name:Test Plunge\nManaCost:1 B\nTypes:Sorcery\n"
               "A:SP$ ChooseNumber | Defined$ You | Min$ 0 | Max$ 3 | SubAbility$ DBDraw\n"
               "SVar:DBDraw:DB$ Draw | Defined$ You | NumCards$ X | UnlessCost$ PayLife<X> | UnlessPayer$ You | "
               "UnlessSwitched$ True\n"
               "SVar:X:Count$ChosenNumber\n"},
    {"heal", "Name:Test Heal Three\nManaCost:W\nTypes:Sorcery\nA:SP$ GainLife | Defined$ You | LifeAmount$ 3\n"},
    // Scent of Brine's shape: reveal any number of blue cards, then owe {1} for each remembered card.
    {"blue", "Name:Test Blue\nManaCost:U\nTypes:Instant\n"},
    {"scent", "Name:Test Scent\nManaCost:1 U\nTypes:Sorcery\n"
              "A:SP$ Reveal | Defined$ You | RevealValid$ Card.Blue | AnyNumber$ True | RememberRevealed$ True | "
              "SubAbility$ DBThen\n"
              "SVar:DBThen:DB$ GainLife | LifeAmount$ 1 | UnlessCost$ ScentX | UnlessPayer$ You | "
              "UnlessSwitched$ True\n"
              "SVar:ScentX:Remembered$Amount\n"},
    // Scent of Brine verbatim shape: Counter's default payer is the targeted spell's controller.
    {"scenttarget", "Name:Test Scent Target\nManaCost:1 U\nTypes:Instant\n"
                    "A:SP$ Reveal | Defined$ You | RevealValid$ Card.Blue | AnyNumber$ True | RememberRevealed$ True | "
                    "SubAbility$ DBCounter\n"
                    "SVar:DBCounter:DB$ Counter | TargetType$ Spell | ValidTgts$ Card | UnlessCost$ ScentX | "
                    "SubAbility$ DBCleanup\n"
                    "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
                    "SVar:ScentX:Remembered$Amount\n"},
    // Well of Lost Dreams (the real script): the bound is the life the trigger event gained.
    {"well", kWell},
};

// No number is picked before the unless reads it: nothing can say what is owed.
const char *kLone =
    "Name:Test Lone\nManaCost:1 U\nTypes:Sorcery\n"
    "A:SP$ Draw | NumCards$ 1 | UnlessCost$ X | UnlessPayer$ You | UnlessSwitched$ True\nSVar:X:Count$ChosenNumber\n";

// The payer is not the one who picked the number.
const char *kOtherPayer =
    "Name:Test Other\nManaCost:1 U\nTypes:Sorcery\n"
    "A:SP$ ChooseNumber | Defined$ You | Max$ 3 | SubAbility$ DBDraw\n"
    "SVar:DBDraw:DB$ Draw | NumCards$ 1 | UnlessCost$ X | UnlessPayer$ Player.Opponent | UnlessSwitched$ True\n"
    "SVar:X:Count$ChosenNumber\n";

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (const char *name :
         {"Test Study", "Test Plunge", "Test Heal Three", "Well of Lost Dreams", "Test Scent", "Test Scent Target"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Test Blue", "main");
    }
    return deck.writeToString_Native().toStdString();
}

QStringList reasonsOf(const char *text)
{
    const rules::CardScript script = rules::CardScript::parse(QString::fromUtf8(text));
    QStringList all;
    for (const rules::CardFace &face : script.faces) {
        const rules::FaceSupport support = rules::checkSupport(face);
        all += support.vetoReasons;
        for (const rules::AbilitySupport &ability : support.abilities) {
            all += ability.reasons;
        }
    }
    return all;
}

class T8796aGame : public ::testing::Test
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
        resolveFromUnder(player, cmd.card_id(), ges);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    Response::ResponseCode stackArrow(Server_Player *from, Server_Card *source, Server_Player *to, Server_Card *target)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_CreateArrow::ext);
        cmd->set_start_player_id(from->getPlayerId());
        cmd->set_start_zone(ZoneNames::STACK);
        cmd->set_start_card_id(source->getId());
        cmd->set_target_player_id(to->getPlayerId());
        cmd->set_target_zone(ZoneNames::STACK);
        cmd->set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        resolveFromUnder(from, command, ges);
        return from->processGameCommand(command, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    unsigned pendingId() const
    {
        return game->getPendingResolve() ? game->getPendingResolve()->promptId : 0;
    }

    Response::ResponseCode answerAs(Server_Player *player, unsigned option, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(pendingId());
        cmd.add_option(option);
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    Response::ResponseCode answer(unsigned option, GameEventStorage &ges)
    {
        return answerAs(players[0], option, ges);
    }

    void giveMana(Server_Player *player, QChar type, int amount)
    {
        const int id = ManaTapper::counterIdFor(player, type);
        ASSERT_GE(id, 0);
        ASSERT_TRUE(player->getCounters().value(id)->setCount(amount));
    }

    int manaOf(Server_Player *player, QChar type) const
    {
        const int id = ManaTapper::counterIdFor(player, type);
        return id < 0 ? 0 : player->getCounters().value(id)->getCount();
    }

    /// Puts @p count bears in the first player's hand (the opening hand isn't drawn here).
    void fillHand(int count)
    {
        for (int i = 0; i < count; ++i) {
            const QList<Server_Card *> cards = zone(players[0], ZoneNames::DECK)->getCards();
            int index = 0;
            while (index < cards.size() && cards[index]->getName() != QLatin1String("Test Bear")) {
                ++index;
            }
            ASSERT_LT(index, cards.size());
            CardToMove move;
            move.set_card_id(index);
            GameEventStorage ges;
            ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::DECK), {&move},
                                           zone(players[0], ZoneNames::HAND), 0, 0),
                      Response::RespOk);
        }
    }

    static QString noticeText(const GameEventStorage &ges)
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
};

int handSize(Server_Player *p)
{
    return p->getZones().value(ZoneNames::HAND)->getCards().size();
}

const QString kReason = QStringLiteral("unless:cost:ChosenNumber");

TEST(T8796aParser, ThePickersOwnPaymentIsNoLongerRefused)
{
    EXPECT_FALSE(reasonsOf("Name:Test Study\nManaCost:1 U\nTypes:Sorcery\n"
                           "A:SP$ ChooseNumber | Defined$ You | Min$ 0 | Max$ 3 | SubAbility$ DBDraw\n"
                           "SVar:DBDraw:DB$ Draw | Defined$ You | NumCards$ X | UnlessCost$ X | UnlessPayer$ You | "
                           "UnlessSwitched$ True\nSVar:X:Count$ChosenNumber\n")
                     .contains(kReason));
}

TEST(T8796aParser, WithNoEarlierPickOrAnotherPayerItStaysManual)
{
    EXPECT_TRUE(reasonsOf(kLone).contains(kReason));
    EXPECT_TRUE(reasonsOf(kOtherPayer).contains(kReason));
}

// Plunge into Darkness with Entwine: a bound that reads the game may depend on an earlier link the plan has not
// applied.
TEST(T8796aParser, ABoundThatReadsTheGameStaysManual)
{
    EXPECT_TRUE(reasonsOf("Name:Test Plunge\nManaCost:1 B\nTypes:Sorcery\n"
                          "A:SP$ ChooseNumber | Defined$ You | Min$ 0 | Max$ LifeX | SubAbility$ DBDraw\n"
                          "SVar:DBDraw:DB$ Draw | Defined$ You | NumCards$ X | UnlessCost$ PayLife<X> | "
                          "UnlessPayer$ You | UnlessSwitched$ True\nSVar:X:Count$ChosenNumber\n"
                          "SVar:LifeX:Count$YourLifeTotal/LimitMin.0\n")
                    .contains(kReason));
}

TEST(T8796aParser, TheRealGalvanicDischargeAndWellNoLongerNeedTheHandPayment)
{
    EXPECT_FALSE(reasonsOf(kGalvanic).contains(kReason)) << reasonsOf(kGalvanic).join(", ").toStdString();
    EXPECT_FALSE(reasonsOf(kWell).contains(kReason)) << reasonsOf(kWell).join(", ").toStdString();
}

// Any other SVar bound stays refused, even one that looks like the supported pair.
TEST(T8796aParser, AnUnsupportedSVarBoundStaysManual)
{
    EXPECT_TRUE(reasonsOf("Name:Test Cap\nManaCost:1 U\nTypes:Sorcery\n"
                          "A:SP$ ChooseNumber | Defined$ You | Min$ 0 | Max$ Cap | SubAbility$ DBDraw\n"
                          "SVar:DBDraw:DB$ Draw | Defined$ You | NumCards$ X | UnlessCost$ X | UnlessPayer$ You | "
                          "UnlessSwitched$ True\nSVar:X:Count$ChosenNumber\nSVar:Cap:Count$YourCountersPoison\n")
                    .contains(kReason));
}

// TriggerCount$LifeAmount is only carried by LifeGained, LifeLost and PayLife triggers.
TEST(T8796aParser, ALifeAmountBoundOnAnotherTriggerModeStaysManual)
{
    QString text = QString::fromUtf8(kWell);
    text.replace(QStringLiteral("Mode$ LifeGained | ValidPlayer$ You"),
                 QStringLiteral("Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self"));
    EXPECT_TRUE(reasonsOf(text.toUtf8().constData()).contains(kReason));
}

TEST_F(T8796aGame, WellOfLostDreamsOffersUpToTheLifeGained)
{
    startGame();
    ASSERT_NE(put(players[0], "Well of Lost Dreams"), nullptr);
    const int colorless = ManaTapper::counterIdFor(players[0], QLatin1Char('C'));
    ASSERT_GE(colorless, 0);
    ASSERT_TRUE(players[0]->getCounters().value(colorless)->setCount(3));
    // Three life gained by a resolving GainLife spell.
    Server_Card *heal = put(players[0], "Test Heal Three", ZoneNames::STACK);
    ASSERT_NE(heal, nullptr);
    GameEventStorage ges;
    {
        // As a client sends it: the command path is what offers the triggers the resolve noted.
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(heal->getId());
        ResponseContainer rc(0);
        resolveFromUnder(players[0], command, ges);
        ASSERT_EQ(players[0]->processGameCommand(command, rc, ges), Response::RespOk);
    }
    ges.sendToGame(game);
    Server_Card *offer = nullptr;
    for (Server_Card *card : zone(players[0], ZoneNames::STACK)->getCards()) {
        if (card->isOfferedTrigger() && card->getName() == QLatin1String("Well of Lost Dreams")) {
            offer = card;
        }
    }
    {
        QStringList names;
        for (Server_Card *card : zone(players[0], ZoneNames::STACK)->getCards()) {
            names << card->getName();
        }
        ASSERT_NE(offer, nullptr) << "stack: " << names.join(",").toStdString() << " life "
                                  << players[0]->getLifeTotal() << " pending " << (game->getPendingResolve() != nullptr)
                                  << " notice " << noticeText(ges).toStdString();
    }
    const int hand = handSize(players[0]);
    GameEventStorage fired;
    ASSERT_EQ(resolve(players[0], offer, fired), Response::RespOk) << noticeText(fired).toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->spec.options.size(), 4); // 0 .. 3 life gained
    GameEventStorage picked;
    ASSERT_EQ(answer(2, picked), Response::RespOk) << noticeText(picked).toStdString();
    if (game->getPendingResolve()) {
        GameEventStorage paid;
        ASSERT_EQ(answer(0, paid), Response::RespOk) << noticeText(paid).toStdString();
    }
    EXPECT_EQ(handSize(players[0]), hand + 2);
}

TEST_F(T8796aGame, PayingTheChosenAmountOfManaDrawsThatMany)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Study", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const int colorless = ManaTapper::counterIdFor(players[0], QLatin1Char('C'));
    ASSERT_GE(colorless, 0);
    ASSERT_TRUE(players[0]->getCounters().value(colorless)->setCount(3));
    const int hand = handSize(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->spec.options.size(), 4); // 0 .. 3
    GameEventStorage picked;
    ASSERT_EQ(answer(2, picked), Response::RespOk) << noticeText(picked).toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the payer is asked once the number is known";
    EXPECT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::UnlessPay);
    GameEventStorage paid;
    ASSERT_EQ(answer(0, paid), Response::RespOk) << noticeText(paid).toStdString();
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(handSize(players[0]), hand + 2);
    EXPECT_EQ(players[0]->getCounters().value(colorless)->getCount(), 1);
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(handSize(players[0]), hand);
    EXPECT_EQ(players[0]->getCounters().value(colorless)->getCount(), 3) << "the mana is one undo unit with the effect";
}

TEST_F(T8796aGame, DecliningToPayDoesNothing)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Study", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const int colorless = ManaTapper::counterIdFor(players[0], QLatin1Char('C'));
    ASSERT_TRUE(players[0]->getCounters().value(colorless)->setCount(3));
    const int hand = handSize(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    GameEventStorage picked;
    ASSERT_EQ(answer(2, picked), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    GameEventStorage declined;
    ASSERT_EQ(answer(1, declined), Response::RespOk);
    EXPECT_EQ(handSize(players[0]), hand);
    EXPECT_EQ(players[0]->getCounters().value(colorless)->getCount(), 3);
}

TEST_F(T8796aGame, ChoosingZeroOwesNothingAndAsksNothing)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Study", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const int hand = handSize(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    GameEventStorage picked;
    ASSERT_EQ(answer(0, picked), Response::RespOk) << noticeText(picked).toStdString();
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(handSize(players[0]), hand);
}

// Scent of Brine's shape (#2882): the cost SVar is Remembered$Amount from the Reveal link before it.
TEST_F(T8796aGame, ARememberedAmountCostIsAskedForTheCardsRevealed)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Scent", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    put(players[0], "Test Blue", ZoneNames::HAND);
    put(players[0], "Test Blue", ZoneNames::HAND);
    put(players[0], "Test Bear", ZoneNames::HAND); // not blue: not offered
    giveMana(players[0], 'G', 2);
    const int life = players[0]->getCounters().value(0)->getCount();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr) << "Reveal asks how many blue cards to reveal";
    Command_PromptResponse reveal;
    reveal.set_prompt_id(pendingId());
    reveal.add_option(0);
    reveal.add_option(1);
    ResponseContainer rc(0);
    GameEventStorage afterReveal;
    ASSERT_EQ(players[0]->cmdPromptResponse(reveal, rc, afterReveal), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the unless payment is asked";
    EXPECT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::UnlessPay);
    GameEventStorage afterPay;
    ASSERT_EQ(answer(0, afterPay), Response::RespOk); // pay {2}
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(manaOf(players[0], 'G'), 0) << "two revealed cards owe {{2}}";
    EXPECT_EQ(players[0]->getCounters().value(0)->getCount(), life + 1) << "switched: paying lets the effect happen";
}

TEST_F(T8796aGame, AScentOfBrineCounterOwesForTheRevealedCards)
{
    startGame();
    Server_Card *scent = put(players[0], "Test Scent Target", ZoneNames::STACK);
    Server_Card *target = put(players[1], "Test Study", ZoneNames::STACK);
    ASSERT_TRUE(scent && target);
    ASSERT_EQ(stackArrow(players[0], scent, players[1], target), Response::RespOk);
    put(players[0], "Test Blue", ZoneNames::HAND);
    put(players[0], "Test Blue", ZoneNames::HAND);
    giveMana(players[1], 'G', 2);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], scent, ges), Response::RespOk) << noticeText(ges).toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr) << "Reveal asks how many blue cards to reveal";
    Command_PromptResponse reveal;
    reveal.set_prompt_id(pendingId());
    reveal.add_option(0);
    reveal.add_option(1);
    ResponseContainer rc(0);
    GameEventStorage afterReveal;
    ASSERT_EQ(players[0]->cmdPromptResponse(reveal, rc, afterReveal), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the unless payment is asked";
    EXPECT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::UnlessPay);
    EXPECT_EQ(game->getPendingResolve()->spec.responderId, players[1]->getPlayerId())
        << "the targeted spell's controller is the payer, not the caster";
    EXPECT_TRUE(game->getPendingResolve()->spec.text.contains(QStringLiteral("Test Study")))
        << game->getPendingResolve()->spec.text.toStdString();
    GameEventStorage afterPay;
    ASSERT_EQ(answerAs(players[1], 0, afterPay), Response::RespOk); // pay {2}
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(manaOf(players[1], 'G'), 0);
    EXPECT_TRUE(zone(players[1], ZoneNames::STACK)->getCards().contains(target)) << "paying leaves the spell";
}

TEST_F(T8796aGame, AScentOfBrineDeclinedCounterCountersTheSpell)
{
    startGame();
    Server_Card *scent = put(players[0], "Test Scent Target", ZoneNames::STACK);
    Server_Card *target = put(players[1], "Test Study", ZoneNames::STACK);
    ASSERT_TRUE(scent && target);
    ASSERT_EQ(stackArrow(players[0], scent, players[1], target), Response::RespOk);
    put(players[0], "Test Blue", ZoneNames::HAND);
    put(players[0], "Test Blue", ZoneNames::HAND);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], scent, ges), Response::RespOk) << noticeText(ges).toStdString();
    Command_PromptResponse reveal;
    reveal.set_prompt_id(pendingId());
    reveal.add_option(0);
    reveal.add_option(1);
    ResponseContainer rc(0);
    GameEventStorage afterReveal;
    ASSERT_EQ(players[0]->cmdPromptResponse(reveal, rc, afterReveal), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    GameEventStorage afterDecline;
    ASSERT_EQ(answerAs(players[1], 1, afterDecline), Response::RespOk); // don't pay
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_FALSE(zone(players[1], ZoneNames::STACK)->getCards().contains(target));
    EXPECT_TRUE(zone(players[1], ZoneNames::GRAVE)->getCards().contains(target))
        << "the declined counter spell goes to its owner's graveyard";
}

TEST_F(T8796aGame, AScentOfBrineRevealingNoCardsAsksNobody)
{
    startGame();
    Server_Card *scent = put(players[0], "Test Scent Target", ZoneNames::STACK);
    Server_Card *target = put(players[1], "Test Study", ZoneNames::STACK);
    ASSERT_TRUE(scent && target);
    ASSERT_EQ(stackArrow(players[0], scent, players[1], target), Response::RespOk);
    // Leave no blue cards in the caster's hand for the reveal.
    for (Server_Card *card : QList<Server_Card *>(zone(players[0], ZoneNames::HAND)->getCards())) {
        if (card->getName() == QLatin1String("Test Blue")) {
            CardToMove move;
            move.set_card_id(card->getId());
            GameEventStorage moved;
            ASSERT_EQ(players[0]->moveCard(moved, zone(players[0], ZoneNames::HAND), {&move},
                                           zone(players[0], ZoneNames::GRAVE), 0, 0),
                      Response::RespOk);
        }
    }
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], scent, ges), Response::RespOk) << noticeText(ges).toStdString();
    if (game->getPendingResolve() != nullptr) {
        ASSERT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::PickCards);
        Command_PromptResponse reveal;
        reveal.set_prompt_id(pendingId());
        ResponseContainer rc(0);
        GameEventStorage afterReveal;
        ASSERT_EQ(players[0]->cmdPromptResponse(reveal, rc, afterReveal), Response::RespOk);
    }
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "paying nothing asks nobody";
    EXPECT_TRUE(zone(players[1], ZoneNames::STACK)->getCards().contains(target));
}

TEST_F(T8796aGame, PayingLifeForTheChosenAmount)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Plunge", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const int hand = handSize(players[0]);
    const int life = players[0]->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    GameEventStorage picked;
    ASSERT_EQ(answer(2, picked), Response::RespOk) << noticeText(picked).toStdString();
    if (game->getPendingResolve()) {
        GameEventStorage paid;
        ASSERT_EQ(answer(0, paid), Response::RespOk) << noticeText(paid).toStdString();
    }
    EXPECT_EQ(handSize(players[0]), hand + 2);
    EXPECT_EQ(players[0]->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount(), life - 2);
}

} // namespace
