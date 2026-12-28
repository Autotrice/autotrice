/** @file train_t8_535_enters_with_counters_bloodthirst_sunburst_rave_test.cpp
 *  @brief t8-535: Bloodthirst, Sunburst and Ravenous expand into etbCounter lines the server applies as the
 *         permanent enters. Scripts are made-up cards in Forge syntax.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_keyword_statics.h"
#include "game/server_player.h"
#include "game/server_sba.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QList>
#include <QProcessEnvironment>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_game_say.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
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

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"myr", "Name:Test Sun Myr\nManaCost:2\nTypes:Artifact Creature Myr\nPT:0/0\nK:Sunburst\n"},
    {"goblet", "Name:Test Goblet\nManaCost:3\nTypes:Artifact\nK:Sunburst\n"},
    {"thirst", "Name:Test Thirst\nManaCost:2\nTypes:Creature Vampire\nPT:1/1\nK:Bloodthirst:2\n"},
    {"thirstx", "Name:Test Thirst X\nManaCost:2\nTypes:Creature Vampire\nPT:1/1\nK:Bloodthirst:X\n"
                "SVar:X:Count$CardPower\n"},
    {"horde", "Name:Test Horde\nManaCost:X G\nTypes:Creature Gnome\nPT:0/0\nK:Ravenous\nSVar:X:Count$xPaid\n"},
    {"clash", "Name:Test Clash\nManaCost:2\nTypes:Creature Elf\nPT:1/1\nK:Sunburst\n"
              "SVar:SunburstCount:Count$Valid Creature\n"},
    {"zap", "Name:Test Zap\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | Defined$ Player.Opponent | NumDmg$ 2\n"},
};

/// The Forge cardsfolder: FORGE_CARDSFOLDER is the folder itself, or the Forge checkout root.
QString cardsFolder()
{
    QString root = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    if (!root.isEmpty() && QFile::exists(root + QStringLiteral("/forge-gui/res/cardsfolder"))) {
        root += QStringLiteral("/forge-gui/res/cardsfolder");
    }
    return root;
}

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Sun Myr", "Test Goblet", "Test Thirst", "Test Thirst X", "Test Horde",
                             "Test Clash", "Test Zap"}) {
        deck.addCard(name, "main");
    }
    for (int copy = 0; copy < 2; ++copy) {
        for (const char *name : {"Test Thirst", "Test Thirst X", "Test Horde", "Test Zap"}) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class EnterCountersKeywordsTest : public ::testing::Test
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

    static Server_Card *offerOn(Server_Player *player)
    {
        for (Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                return card;
            }
        }
        return nullptr;
    }

    /// The first card called @p name in @p player's hand, drawn from the library when it is not there.
    Server_Card *inHandOf(Server_Player *player, const QString &name)
    {
        for (Server_Card *card : zone(player, ZoneNames::HAND)->getCards()) {
            if (card->getName() == name) {
                return card;
            }
        }
        const QList<Server_Card *> deck = zone(player, ZoneNames::DECK)->getCards();
        for (int i = 0; i < deck.size(); ++i) {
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
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Resolves the trigger offered on @p player's stack, if any; returns whether there was one.
    bool resolveOffer(Server_Player *player)
    {
        Server_Card *offer = offerOn(player);
        if (!offer) {
            return false;
        }
        Command_ResolveCard cmd;
        cmd.set_card_id(offer->getId());
        ResponseContainer local(0);
        GameEventStorage ges;
        EXPECT_EQ(player->cmdResolveCard(cmd, local, ges), Response::RespOk);
        return true;
    }

    /// Hand -> stack, X recorded as @p x (as a paid cast records it), then -> battlefield.
    Server_Card *castX(Server_Player *player, Server_Card *card, int x)
    {
        Server_Card *onStack = card ? move(player, card, ZoneNames::STACK) : nullptr;
        if (!onStack) {
            return nullptr;
        }
        onStack->setXPaid(x);
        return move(player, onStack, ZoneNames::TABLE);
    }

    /// Player 0 casts and resolves Test Zap: two damage to the opponent.
    void zap()
    {
        Server_Card *inHand = put(players[0], "Test Zap");
        ASSERT_NE(inHand, nullptr);
        Server_Card *hand = move(players[0], inHand, ZoneNames::HAND);
        Server_Card *onStack = hand ? move(players[0], hand, ZoneNames::STACK) : nullptr;
        ASSERT_NE(onStack, nullptr);
        setPool(players[0], {0, 0, 0, 1, 0, 0});
        ASSERT_EQ(payCost(players[0], onStack, {0, 0, 0, 1, 0, 0}), Response::RespOk);
        Command_ResolveCard cmd;
        cmd.set_card_id(onStack->getId());
        ResponseContainer local(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdResolveCard(cmd, local, ges), Response::RespOk);
    }

    /// Sets @p player's mana pool to @p wubrgc (the w, u, b, r, g, c counters).
    void setPool(Server_Player *player, std::initializer_list<int> wubrgc)
    {
        game->setActivePhase(3); // transition before filling pool so step change doesn't clear it
        const char *names[] = {"w", "u", "b", "r", "g", "x"};
        int i = 0;
        for (int value : wubrgc) {
            for (Server_Counter *c : player->getCounters()) {
                if (c->getName() == QLatin1String(names[i])) {
                    (void)c->setCount(value); // false when unchanged; the test only needs the value set
                }
            }
            ++i;
        }
    }

    /// Pays the cost of @p spell on the stack with exactly @p wubrgc from the pool (Command_PayCost).
    Response::ResponseCode payCost(Server_Player *player, const Server_Card *spell, std::initializer_list<int> wubrgc)
    {
        game->setActivePhase(3); // first main phase: the automated cast step checks sorcery timing
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_PayCost::ext);
        cmd->set_card_id(spell->getId());
        const QList<int> p(wubrgc);
        auto *m = cmd->mutable_payment();
        m->set_w(p[0]);
        m->set_u(p[1]);
        m->set_b(p[2]);
        m->set_r(p[3]);
        m->set_g(p[4]);
        m->set_c(p[5]);
        return send(player, command);
    }

    Response::ResponseCode undoMana(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoMana::ext);
        return send(player, command);
    }

    /// Hand -> stack, paid from @p wubrgc, then -> battlefield.
    Server_Card *castPaid(Server_Player *player, Server_Card *card, std::initializer_list<int> wubrgc)
    {
        Server_Card *inHand =
            card->getZone()->getName() == QLatin1String(ZoneNames::HAND) ? card : move(player, card, ZoneNames::HAND);
        Server_Card *onStack = inHand ? move(player, inHand, ZoneNames::STACK) : nullptr;
        if (!onStack) {
            return nullptr;
        }
        setPool(player, wubrgc);
        const Response::ResponseCode paid = payCost(player, onStack, wubrgc);
        EXPECT_EQ(paid, Response::RespOk);
        auto *re = dynamic_cast<Response_PayCost *>(rc.getResponseExtension());
        if (paid != Response::RespOk && re) {
            for (const std::string &issue : re->issues()) {
                ADD_FAILURE() << issue;
            }
        }
        return move(player, onStack, ZoneNames::TABLE);
    }

    /// Adds a real Forge script (relative to the cardsfolder) to the library; skips the test when unset.
    void loadReal(const char *rel)
    {
        if (cardsFolder().isEmpty()) {
            GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
        }
        QFile file(cardsFolder() + QStringLiteral("/") + QString::fromLatin1(rel));
        ASSERT_TRUE(file.open(QIODevice::ReadOnly)) << rel;
        server.library.addScript(rel, QString::fromUtf8(file.readAll()));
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

int p1p1(Server_Card *card)
{
    return card->getCounter(card->counterIdForType("P1P1"));
}
} // namespace

TEST_F(EnterCountersKeywordsTest, SunburstCreatureGetsPlusOneCountersPerColourSpent)
{
    Server_Card *direct = put(players[0], "Test Sun Myr"); // not cast: no colours were spent
    ASSERT_NE(direct, nullptr);
    EXPECT_EQ(p1p1(direct), 0);
    Server_Card *cast = castPaid(players[0], direct, {1, 1, 0, 0, 0, 1}); // white and blue
    ASSERT_NE(cast, nullptr);
    EXPECT_EQ(p1p1(cast), 2) << "spent " << cast->getManaSpent().size() << " first "
                             << (cast->getManaSpent().isEmpty() ? -1 : cast->getManaSpent()[0]) << " from "
                             << cast->getEnteredCastFrom().toStdString();
}

TEST_F(EnterCountersKeywordsTest, SunburstNoncreatureGetsChargeCounters)
{
    Server_Card *cast = castPaid(players[0], put(players[0], "Test Goblet"), {1, 1, 1, 0, 0, 0});
    ASSERT_NE(cast, nullptr);
    EXPECT_EQ(cast->getCounter(cast->counterIdForType("CHARGE")), 3);
    EXPECT_EQ(p1p1(cast), 0);
}

TEST_F(EnterCountersKeywordsTest, SunburstManualCastPutsNoCountersAndExpansionIsRecognised)
{
    Server_Card *myr = put(players[0], "Test Sun Myr");
    ASSERT_NE(myr, nullptr);
    Server_Card *inHand = move(players[0], myr, ZoneNames::HAND);
    Server_Card *onStack = inHand ? move(players[0], inHand, ZoneNames::STACK) : nullptr;
    ASSERT_NE(onStack, nullptr);
    Server_Card *manual = move(players[0], onStack, ZoneNames::TABLE); // nothing was paid: unknown, by hand
    ASSERT_NE(manual, nullptr);
    EXPECT_EQ(p1p1(manual), 0);
    const rules::CardScript myrScript = rules::CardScript::parse(QString::fromUtf8(kScripts[1][1]));
    const rules::CardFace *face = &myrScript.faces[0];
    ASSERT_NE(face, nullptr);
    EXPECT_TRUE(face->keywords.contains(
        QStringLiteral("etbCounter:P1P1:SunburstCount:Sunburst - enters with a counter for each color spent")));
    EXPECT_EQ(face->svars.value(QStringLiteral("SunburstCount")), QStringLiteral("Count$Converge"));
    const rules::CardScript gobletScript = rules::CardScript::parse(QString::fromUtf8(kScripts[2][1]));
    const rules::CardFace *goblet = &gobletScript.faces[0];
    ASSERT_NE(goblet, nullptr);
    EXPECT_TRUE(goblet->keywords.contains(
        QStringLiteral("etbCounter:CHARGE:SunburstCount:Sunburst - enters with a counter for each color spent")));
}

TEST_F(EnterCountersKeywordsTest, BloodthirstNeedsDamageToAnOpponentThisTurn)
{
    Server_Card *none = put(players[0], "Test Thirst");
    ASSERT_NE(none, nullptr);
    EXPECT_EQ(p1p1(none), 0);
    zap();
    Server_Card *after = put(players[0], "Test Thirst");
    ASSERT_NE(after, nullptr);
    EXPECT_EQ(p1p1(after), 2);
    Server_Card *x = put(players[0], "Test Thirst X"); // Bloodthirst X: the damage dealt, not the face's own X
    ASSERT_NE(x, nullptr);
    EXPECT_EQ(p1p1(x), 2);
}

TEST_F(EnterCountersKeywordsTest, RavenousFiveXPutsFiveCountersAndDrawsACard)
{
    Server_Card *horde = inHandOf(players[0], "Test Horde");
    const int handBefore = zone(players[0], ZoneNames::HAND)->getCards().size();
    Server_Card *five = castX(players[0], horde, 5);
    ASSERT_NE(five, nullptr);
    EXPECT_EQ(p1p1(five), 5);
    EXPECT_TRUE(resolveOffer(players[0])); // the draw trigger is offered
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore - 1 + 1);
}

TEST_F(EnterCountersKeywordsTest, RavenousFourXPutsFourCountersAndDrawsNothing)
{
    Server_Card *horde = inHandOf(players[0], "Test Horde");
    const int handBefore = zone(players[0], ZoneNames::HAND)->getCards().size();
    Server_Card *four = castX(players[0], horde, 4);
    ASSERT_NE(four, nullptr);
    EXPECT_EQ(p1p1(four), 4);
    resolveOffer(players[0]); // whether or not it was offered, it draws nothing at X=4
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore - 1);
}

TEST_F(EnterCountersKeywordsTest, ClashingSvarKeepsKeywordManual)
{
    const rules::CardScript clashScript = rules::CardScript::parse(QString::fromUtf8(kScripts[6][1]));
    const rules::CardFace *face = &clashScript.faces[0];
    ASSERT_NE(face, nullptr);
    EXPECT_EQ(face->svars.value(QStringLiteral("SunburstCount")), QStringLiteral("Count$Valid Creature"));
    for (const QString &keyword : face->keywords) {
        EXPECT_FALSE(keyword.startsWith(QLatin1String("etbCounter")));
    }
}

TEST_F(EnterCountersKeywordsTest, CheckKeywordsOnlyReportsExpandedLinesAsAutomated)
{
    auto reasonsOf = [](const char *text) {
        const rules::CardScript script = rules::CardScript::parse(QString::fromUtf8(text));
        QStringList reasons;
        for (const auto &line : rules::checkSupport(script.faces[0]).keywordLines) {
            if (line.family == QLatin1String("Bloodthirst") || line.family == QLatin1String("Sunburst") ||
                line.family == QLatin1String("Ravenous")) {
                reasons += line.reasons;
            }
        }
        return reasons;
    };
    EXPECT_TRUE(reasonsOf(kScripts[1][1]).isEmpty());
    EXPECT_TRUE(reasonsOf(kScripts[3][1]).isEmpty());
    EXPECT_TRUE(reasonsOf(kScripts[5][1]).isEmpty());
    EXPECT_TRUE(reasonsOf(kScripts[6][1]).contains(QStringLiteral("keyword:Sunburst.shape")));
    EXPECT_TRUE(reasonsOf("Name:Dup\nManaCost:2\nTypes:Creature Elf\nPT:1/1\nK:Bloodthirst:1\nK:Bloodthirst:2\n")
                    .contains(QStringLiteral("keyword:Bloodthirst.shape")));
}
