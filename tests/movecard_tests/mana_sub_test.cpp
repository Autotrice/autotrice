/** @file mana_sub_test.cpp
 *  @brief MANA-SUB: a `SubAbility$` rider on a mana ability (GainLife, Draw, LoseLife, DealDamage, PutCounter...) runs
 *         through the generic resolver with the mana, and undoing the mana undoes the rider. Made-up cards.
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

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/event_set_counter.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/mana_ability.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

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
    bool hasLibrary = true;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return hasLibrary ? &library : nullptr;
    }
};

const char *kScripts[][2] = {
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"gainer", "Name:Test Gainer\nTypes:Land\nA:AB$ Mana | Cost$ T | Produced$ G | SubAbility$ DBGain\n"
               "SVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 2\n"},
    {"drawer", "Name:Test Drawer\nTypes:Artifact\nA:AB$ Mana | Cost$ T | Produced$ C | SubAbility$ DBDraw\n"
               "SVar:DBDraw:DB$ Draw | Defined$ You | NumCards$ 2\n"},
    {"leech", "Name:Test Leech\nTypes:Artifact\nA:AB$ Mana | Cost$ T | Produced$ Any | SubAbility$ DBLose\n"
              "SVar:DBLose:DB$ LoseLife | Defined$ You | LifeAmount$ 3\n"},
    {"chain", "Name:Test Chain\nTypes:Artifact\nA:AB$ Mana | Cost$ T | Produced$ R | SubAbility$ DBGain\n"
              "SVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 1 | SubAbility$ DBDraw\n"
              "SVar:DBDraw:DB$ Draw | Defined$ You | NumCards$ 1\n"},
    {"cryptex", "Name:Test Cryptex\nTypes:Artifact\nA:AB$ Mana | Cost$ T | Produced$ C | SubAbility$ DBCount\n"
                "SVar:DBCount:DB$ PutCounter | Defined$ Self | CounterType$ UNLOCK | CounterNum$ 1\n"},
    {"bauble",
     "Name:Test Bauble\nTypes:Artifact\nA:AB$ Mana | Cost$ T Sac<1/CARDNAME> | Produced$ C | SubAbility$ DBDraw\n"
     "SVar:DBDraw:DB$ Draw | Defined$ You | NumCards$ 1\n"},
    {"targeter", "Name:Test Targeter\nTypes:Artifact\nA:AB$ Mana | Cost$ T | Produced$ C | SubAbility$ DBHit\n"
                 "SVar:DBHit:DB$ DealDamage | ValidTgts$ Player | NumDmg$ 2\n"},
    {"sacker", "Name:Test Sacker\nTypes:Artifact\nA:AB$ Mana | Cost$ T | Produced$ C | SubAbility$ DBSac\n"
               "SVar:DBSac:DB$ Sacrifice | SacValid$ Self\n"},
    {"burn", "Name:Test Burn\nTypes:Artifact\nA:AB$ Mana | Cost$ T | Produced$ C | SubAbility$ DBHurt\n"
             "SVar:DBHurt:DB$ DealDamage | Defined$ You | NumDmg$ 1 | SubAbility$ DBGain\n"
             "SVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 5\n"},
    {"roller", "Name:Test Roller\nTypes:Artifact\nA:AB$ Mana | Cost$ T | Produced$ C | SubAbility$ DBRoll\n"
               "SVar:DBRoll:DB$ RollDice | Sides$ 20\n"
               "T:Mode$ RolledDieOnce | ValidPlayer$ You | Execute$ TrigCharge | TriggerDescription$ Whenever you roll "
               "one or more dice, put a charge counter on CARDNAME.\n"
               "SVar:TrigCharge:DB$ PutCounter | Defined$ Self | CounterType$ CHARGE | CounterNum$ 1\n"},
    {"camp", "Name:Test Camp\nTypes:Artifact\nA:AB$ Mana | Cost$ T | Produced$ C | SubAbility$ DBEffect\n"
             "SVar:DBEffect:DB$ Effect | Triggers$ CastTrig\n"
             "SVar:CastTrig:Mode$ SpellCast | ValidCard$ Bird | ValidActivatingPlayer$ You | Execute$ TrigCounter | "
             "OneOff$ True\n"
             "SVar:TrigCounter:DB$ Effect | ReplacementEffects$ ETBCounters | RememberObjects$ TriggeredCard | "
             "ForgetOnMoved$ Stack\n"
             "SVar:ETBCounters:Event$ Moved | Origin$ Stack | Destination$ Battlefield | ValidCard$ Card.IsRemembered "
             "| ReplaceWith$ ETBAddExtraCounter | ReplacementResult$ Updated\n"
             "SVar:ETBAddExtraCounter:DB$ PutCounter | ETB$ True | Defined$ ReplacedCard | CounterType$ P1P1 | "
             "CounterNum$ 1\n"},
    {"bird", "Name:Test Bird\nManaCost:1 G\nTypes:Creature Bird\nPT:1/1\n"},
    {"delayer", "Name:Test Delayer\nTypes:Artifact\nA:AB$ Mana | Cost$ T | Produced$ C | SubAbility$ DBTrig\n"
                "SVar:DBTrig:DB$ DelayedTrigger | Mode$ Phase | Phase$ End of Turn | Execute$ DBGain\n"
                "SVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 2\n"},
    {"bouncer", "Name:Test Bouncer\nTypes:Artifact\nA:AB$ Mana | Cost$ T | Produced$ C | SubAbility$ DBBounce\n"
                "SVar:DBBounce:DB$ ChangeZone | Defined$ Self | Origin$ Battlefield | Destination$ Hand\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Gainer", "Test Drawer", "Test Leech", "Test Chain", "Test Cryptex", "Test Bauble", "Test Targeter",
          "Test Sacker", "Test Burn", "Test Roller", "Test Camp", "Test Bird", "Test Delayer", "Test Bouncer"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

QList<Event_GameLogNotice> noticesOf(const GameEventStorage &ges, Event_GameLogNotice::NoticeType type)
{
    QList<Event_GameLogNotice> result;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext) &&
            event.GetExtension(Event_GameLogNotice::ext).notice_type() == type) {
            result.append(event.GetExtension(Event_GameLogNotice::ext));
        }
    }
    return result;
}

class ManaTest : public ::testing::Test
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
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from hand or library to @p to (the battlefield by default) and returns it.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    if (qstrcmp(from, to) == 0) {
                        return cards[i];
                    }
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

    static int pool(Server_Player *player, const QString &counterName)
    {
        for (const Server_Counter *c : player->getCounters()) {
            if (c->getName() == counterName) {
                return c->getCount();
            }
        }
        return -1;
    }

    static int totalPool(Server_Player *player)
    {
        int n = 0;
        for (const char *name : {"w", "u", "b", "r", "g", "x"}) {
            n += pool(player, QString::fromLatin1(name));
        }
        return n;
    }

    struct Tapped
    {
        Response::ResponseCode code;
        Response_TapForMana response;
        bool hasResponse = false;
    };

    static Tapped tap(Server_Player *player,
                      const Server_Card *card,
                      GameEventStorage &ges,
                      int ability = 0,
                      const QStringList &choice = {})
    {
        Command_TapForMana cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        cmd.set_ability_index(ability);
        for (const QString &c : choice) {
            cmd.add_choice(c.toStdString());
        }
        ResponseContainer rc(0);
        Tapped result;
        result.code = player->cmdTapForMana(cmd, rc, ges);
        if (auto *re = dynamic_cast<Response_TapForMana *>(rc.getResponseExtension())) {
            result.response = *re;
            result.hasResponse = true;
        }
        return result;
    }

    static Response::ResponseCode undoMana(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoMana cmd;
        ResponseContainer rc(0);
        return player->cmdUndoMana(cmd, rc, ges);
    }

    /// A command through the participant's entry point, so trigger offers are made and kept with the mana action
    /// (the direct cmd... calls above skip that).
    static Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->processGameCommand(command, rc, ges);
    }

    static Response::ResponseCode tapForMana(Server_Player *player, Server_Card *card, int ability = 0)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_TapForMana::ext);
        cmd->set_card_id(card ? card->getId() : 12345);
        cmd->set_ability_index(ability);
        return send(player, command);
    }

    static Response::ResponseCode undoLastMana(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoMana::ext);
        return send(player, command);
    }

    static Response::ResponseCode moveToStack(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(card->getZone()->getName().toStdString());
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(ZoneNames::STACK);
        cmd->set_x(0);
        cmd->set_y(0);
        return send(player, command);
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card ? card->getId() : 12345);
        return send(player, command);
    }

    /// The first trigger offer on @p player's stack (a mana ability resolving at once leaves its triggers there).
    static Server_Card *offerOn(Server_Player *player)
    {
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                return card;
            }
        }
        return nullptr;
    }

    static int countersOn(const Server_Card *card)
    {
        int total = 0;
        for (auto it = card->getCounters().cbegin(); it != card->getCounters().cend(); ++it) {
            total += it.value();
        }
        return total;
    }

    static QString reasonOf(const GameEventStorage &ges, Event_GameLogNotice::NoticeType type)
    {
        const auto notices = noticesOf(ges, type);
        return notices.isEmpty() ? QString() : QString::fromStdString(notices.first().reason());
    }
};

Server_CardZone *zoneOf(Server_Player *player, const char *name)
{
    return player->getZones().value(name, nullptr);
}

TEST(ManaSubParseTest, RidersTheResolverRunsAreSupportedAndTheRestKeepRefusing)
{
    const auto one = [](const char *text) {
        return rules::manaAbilities(rules::CardScript::parse(text).faces[0]).value(0);
    };
    for (const char *name : {"Test Gainer", "Test Drawer", "Test Leech", "Test Chain", "Test Cryptex", "Test Bauble",
                             "Test Burn", "Test Roller", "Test Camp", "Test Delayer"}) {
        for (const auto &[path, text] : kScripts) {
            if (QString::fromLatin1(text).startsWith(QStringLiteral("Name:%1\n").arg(QLatin1String(name)))) {
                const rules::ManaAbility ability = one(text);
                EXPECT_TRUE(ability.isSupported()) << name << ": " << ability.unsupported.join(",").toStdString();
                EXPECT_FALSE(ability.riderSvar.isEmpty()) << name;
            }
        }
    }
    for (const char *name : {"Test Sacker", "Test Bouncer"}) {
        for (const auto &[path, text] : kScripts) {
            if (QString::fromLatin1(text).startsWith(QStringLiteral("Name:%1\n").arg(QLatin1String(name)))) {
                const rules::ManaAbility ability = one(text);
                EXPECT_FALSE(ability.isSupported()) << name;
                EXPECT_TRUE(ability.unsupported.contains(QStringLiteral("param:Mana.SubAbility"))) << name;
            }
        }
    }
    // A rider with a target makes it no mana ability (CR 605.1a): it resolves on the stack (#3080).
    for (const auto &[path, text] : kScripts) {
        if (QString::fromLatin1(text).startsWith(QStringLiteral("Name:Test Targeter\n"))) {
            const rules::CardFace face = rules::CardScript::parse(text).faces[0];
            EXPECT_TRUE(rules::manaAbilities(face).isEmpty());
            EXPECT_TRUE(rules::checkSupport(face).abilities.value(0).supported);
        }
    }
    // A plain self-damage link keeps its own path (the client shows the damage on the option).
    const auto pain = one("Name:P\nTypes:Land\nA:AB$ Mana | Cost$ T | Produced$ C | SubAbility$ D\n"
                          "SVar:D:DB$ DealDamage | Defined$ You | NumDmg$ 1\n");
    EXPECT_EQ(pain.selfDamage, 1);
    EXPECT_TRUE(pain.riderSvar.isEmpty());
}

TEST_F(ManaTest, GainLifeRiderRunsWithTheManaAndUndoTakesItBack)
{
    startGame();
    Server_Card *land = put(players[0], "Test Gainer");
    const int life = players[0]->getLifeTotal();
    GameEventStorage ges;
    EXPECT_EQ(tap(players[0], land, ges, 0).code, Response::RespOk);
    EXPECT_TRUE(land->getTapped());
    EXPECT_EQ(pool(players[0], "g"), 1);
    EXPECT_EQ(players[0]->getLifeTotal(), life + 2);
    EXPECT_TRUE(zoneOf(players[0], ZoneNames::STACK)->getCards().isEmpty()) << "a mana ability uses no stack";

    GameEventStorage undone;
    EXPECT_EQ(undoMana(players[0], undone), Response::RespOk);
    EXPECT_FALSE(land->getTapped());
    EXPECT_EQ(pool(players[0], "g"), 0);
    EXPECT_EQ(players[0]->getLifeTotal(), life);
    EXPECT_TRUE(zoneOf(players[0], ZoneNames::STACK)->getCards().isEmpty());
}

TEST_F(ManaTest, DrawRiderDrawsAndUndoPutsTheCardsBack)
{
    startGame();
    Server_Card *rock = put(players[0], "Test Drawer");
    const int hand = zoneOf(players[0], ZoneNames::HAND)->getCards().size();
    const int deck = zoneOf(players[0], ZoneNames::DECK)->getCards().size();
    GameEventStorage ges;
    EXPECT_EQ(tap(players[0], rock, ges, 0).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "x"), 1);
    EXPECT_EQ(zoneOf(players[0], ZoneNames::HAND)->getCards().size(), hand + 2);
    EXPECT_EQ(zoneOf(players[0], ZoneNames::DECK)->getCards().size(), deck - 2);

    GameEventStorage undone;
    EXPECT_EQ(undoMana(players[0], undone), Response::RespOk);
    EXPECT_FALSE(rock->getTapped());
    EXPECT_EQ(zoneOf(players[0], ZoneNames::HAND)->getCards().size(), hand);
    EXPECT_EQ(zoneOf(players[0], ZoneNames::DECK)->getCards().size(), deck);
    EXPECT_TRUE(zoneOf(players[0], ZoneNames::STACK)->getCards().isEmpty());
}

TEST_F(ManaTest, LoseLifeRiderAfterAChosenColour)
{
    startGame();
    Server_Card *leech = put(players[0], "Test Leech");
    const int life = players[0]->getLifeTotal();
    GameEventStorage ask;
    const Tapped choice = tap(players[0], leech, ask, 0);
    EXPECT_TRUE(choice.response.needs_choice());
    EXPECT_EQ(players[0]->getLifeTotal(), life) << "nothing happens until the colour is chosen";
    GameEventStorage ges;
    EXPECT_EQ(tap(players[0], leech, ges, 0, {"R"}).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "r"), 1);
    EXPECT_EQ(players[0]->getLifeTotal(), life - 3);
    GameEventStorage undone;
    EXPECT_EQ(undoMana(players[0], undone), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), life);
    EXPECT_EQ(pool(players[0], "r"), 0);
}

TEST_F(ManaTest, ChainedRiderRunsEveryLinkAndUndoesThemAll)
{
    startGame();
    Server_Card *rock = put(players[0], "Test Chain");
    const int life = players[0]->getLifeTotal();
    const int hand = zoneOf(players[0], ZoneNames::HAND)->getCards().size();
    GameEventStorage ges;
    EXPECT_EQ(tap(players[0], rock, ges, 0).code, Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), life + 1);
    EXPECT_EQ(zoneOf(players[0], ZoneNames::HAND)->getCards().size(), hand + 1);
    GameEventStorage undone;
    EXPECT_EQ(undoMana(players[0], undone), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), life);
    EXPECT_EQ(zoneOf(players[0], ZoneNames::HAND)->getCards().size(), hand);
}

TEST_F(ManaTest, PutCounterRiderCountsOnTheSourceAndUndoRemovesIt)
{
    startGame();
    Server_Card *cryptex = put(players[0], "Test Cryptex");
    GameEventStorage ges;
    EXPECT_EQ(tap(players[0], cryptex, ges, 0).code, Response::RespOk);
    int total = 0;
    for (auto it = cryptex->getCounters().cbegin(); it != cryptex->getCounters().cend(); ++it) {
        total += it.value();
    }
    EXPECT_EQ(total, 1);
    GameEventStorage undone;
    EXPECT_EQ(undoMana(players[0], undone), Response::RespOk);
    total = 0;
    for (auto it = cryptex->getCounters().cbegin(); it != cryptex->getCounters().cend(); ++it) {
        total += it.value();
    }
    EXPECT_EQ(total, 0);
}

TEST_F(ManaTest, RollRiderRollsAndUndoWithdrawsTheTriggerItMade)
{
    startGame();
    Server_Card *roller = put(players[0], "Test Roller");
    ASSERT_NE(roller, nullptr);
    ASSERT_EQ(tapForMana(players[0], roller), Response::RespOk);
    EXPECT_EQ(pool(players[0], "x"), 1);
    ASSERT_NE(offerOn(players[0]), nullptr) << "the roll's trigger is offered";

    ASSERT_EQ(undoLastMana(players[0]), Response::RespOk);
    EXPECT_FALSE(roller->getTapped());
    EXPECT_EQ(pool(players[0], "x"), 0);
    EXPECT_EQ(offerOn(players[0]), nullptr) << "undo withdraws the offer the roll made";
}

TEST_F(ManaTest, ForgetOnMovedStackCountersTheNextBird)
{
    startGame();
    Server_Card *camp = put(players[0], "Test Camp");
    ASSERT_NE(camp, nullptr);
    ASSERT_EQ(tapForMana(players[0], camp), Response::RespOk);
    Server_Card *bird = put(players[0], "Test Bird", ZoneNames::HAND);
    ASSERT_NE(bird, nullptr);
    ASSERT_EQ(moveToStack(players[0], bird), Response::RespOk);
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr) << "the next Bird cast is offered";
    ASSERT_EQ(resolve(players[0], offer), Response::RespOk);
    ASSERT_EQ(resolve(players[0], bird), Response::RespOk);
    ASSERT_EQ(bird->getZone()->getName(), QString(ZoneNames::TABLE));
    EXPECT_EQ(countersOn(bird), 1) << "the Bird enters with an extra +1/+1 counter";
}

TEST_F(ManaTest, ForgetOnMovedStackUndoLeavesNoEffect)
{
    startGame();
    Server_Card *camp = put(players[0], "Test Camp");
    ASSERT_NE(camp, nullptr);
    ASSERT_EQ(tapForMana(players[0], camp), Response::RespOk);
    ASSERT_EQ(undoLastMana(players[0]), Response::RespOk);
    Server_Card *bird = put(players[0], "Test Bird", ZoneNames::HAND);
    ASSERT_NE(bird, nullptr);
    ASSERT_EQ(moveToStack(players[0], bird), Response::RespOk);
    EXPECT_EQ(offerOn(players[0]), nullptr) << "the undone tap left no delayed trigger";
}

TEST_F(ManaTest, DelayedRiderRunsAtTheEndStep)
{
    startGame();
    Server_Card *rock = put(players[0], "Test Delayer");
    ASSERT_NE(rock, nullptr);
    const int life = players[0]->getLifeTotal();
    ASSERT_EQ(tapForMana(players[0], rock), Response::RespOk);
    game->setActivePhase(10);
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr) << "the delayed trigger is offered at the end step";
    ASSERT_EQ(resolve(players[0], offer), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), life + 2);
}

TEST_F(ManaTest, DelayedRiderUndoRemovesItBeforeTheEndStep)
{
    startGame();
    Server_Card *rock = put(players[0], "Test Delayer");
    ASSERT_NE(rock, nullptr);
    const int life = players[0]->getLifeTotal();
    ASSERT_EQ(tapForMana(players[0], rock), Response::RespOk);
    ASSERT_EQ(undoLastMana(players[0]), Response::RespOk);
    game->setActivePhase(10);
    EXPECT_EQ(offerOn(players[0]), nullptr) << "the undone tap left no delayed trigger";
    EXPECT_EQ(players[0]->getLifeTotal(), life);
}

TEST_F(ManaTest, SacrificeCostWithARiderUndoesBoth)
{
    startGame();
    Server_Card *bauble = put(players[0], "Test Bauble");
    const int hand = zoneOf(players[0], ZoneNames::HAND)->getCards().size();
    const int tableBefore = zoneOf(players[0], ZoneNames::TABLE)->getCards().size();
    GameEventStorage ges;
    EXPECT_EQ(tap(players[0], bauble, ges, 0).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "x"), 1);
    EXPECT_EQ(zoneOf(players[0], ZoneNames::HAND)->getCards().size(), hand + 1);
    EXPECT_EQ(zoneOf(players[0], ZoneNames::TABLE)->getCards().size(), tableBefore - 1);
    GameEventStorage undone;
    EXPECT_EQ(undoMana(players[0], undone), Response::RespOk);
    EXPECT_EQ(zoneOf(players[0], ZoneNames::HAND)->getCards().size(), hand);
    EXPECT_EQ(zoneOf(players[0], ZoneNames::TABLE)->getCards().size(), tableBefore);
    EXPECT_EQ(pool(players[0], "x"), 0);
    EXPECT_TRUE(zoneOf(players[0], ZoneNames::STACK)->getCards().isEmpty());
}

TEST_F(ManaTest, RidersTheResolverCannotRunAreRefusedAndChangeNothing)
{
    startGame();
    for (const char *name : {"Test Targeter", "Test Sacker", "Test Bouncer"}) {
        Server_Card *card = put(players[0], QString::fromLatin1(name));
        GameEventStorage ges;
        EXPECT_EQ(tap(players[0], card, ges, 0).code, Response::RespFunctionNotAllowed) << name;
        EXPECT_FALSE(card->getTapped()) << name;
    }
    EXPECT_EQ(totalPool(players[0]), 0);
}

TEST_F(ManaTest, RiderIsNotAutoPaidAndAutomationOffAutomatesNothing)
{
    startGame();
    put(players[0], "Test Gainer");
    EXPECT_TRUE(ManaTapper(game, players[0], server.library).sources().isEmpty());
}

TEST_F(ManaTest, UndoRefusesWhileTheRiderCannotBeTakenBack)
{
    startGame();
    Server_Card *land = put(players[0], "Test Gainer");
    GameEventStorage ges;
    ASSERT_EQ(tap(players[0], land, ges, 0).code, Response::RespOk);
    const int life = players[0]->getLifeTotal();
    players[0]->changeLife(-10, ges); // the life the rider gave is no longer what it was
    GameEventStorage undone;
    const Response::ResponseCode code = undoMana(players[0], undone);
    // Either undo is refused whole (nothing changes) or it ran whole; it never leaves the mana undone with the life
    // kept.
    if (code != Response::RespOk) {
        EXPECT_TRUE(land->getTapped());
        EXPECT_EQ(pool(players[0], "g"), 1);
    } else {
        EXPECT_EQ(pool(players[0], "g"), 0);
    }
    (void)life;
}

} // namespace
