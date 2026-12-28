/** @file t8_538_modular_and_graft_counters_in_moved_out_test.cpp
 *  @brief t8-538: Modular and Graft expand into an etbCounter line plus a trigger the server resolves. Scripts are
 * made-up cards in Forge syntax.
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
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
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
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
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
    {"golem", "Name:Test Golem\nManaCost:2\nTypes:Artifact Creature Golem\nPT:2/2\n"},
    {"recomb", "Name:Test Recombiner\nManaCost:3\nTypes:Artifact Creature Construct\nPT:0/0\nK:Modular:3\n"},
    {"wander", "Name:Test Wanderer\nManaCost:6\nTypes:Artifact Creature Golem\nPT:0/0\nK:Modular:Sunburst\n"},
    {"spider", "Name:Test Spider\nManaCost:1 G\nTypes:Creature Spider\nPT:0/0\nK:Graft:2\n"},
    {"reborn", "Name:Test Reborn\nManaCost:no cost\nTypes:Land\nA:AB$ Mana | Cost$ T | Produced$ G\nK:Graft:1\n"},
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
    for (const char *name :
         {"Test Bear", "Test Golem", "Test Recombiner", "Test Wanderer", "Test Spider", "Test Reborn"}) {
        deck.addCard(name, "main");
    }
    for (int copy = 0; copy < 2; ++copy) {
        for (const char *name : {"Test Bear", "Test Golem"}) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ModularGraftTest : public ::testing::Test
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

TEST_F(ModularGraftTest, ExpansionsAreWrittenAndRecognised)
{
    auto reasonsOf = [](const char *text, const char *family) {
        const rules::CardScript script = rules::CardScript::parse(QString::fromUtf8(text));
        QStringList reasons;
        for (const auto &line : rules::checkSupport(script.faces[0]).keywordLines) {
            if (line.family == QLatin1String(family)) {
                EXPECT_TRUE(line.recognised);
                reasons += line.reasons;
            }
        }
        return reasons;
    };
    EXPECT_TRUE(reasonsOf(kScripts[2][1], "Modular").isEmpty());
    EXPECT_TRUE(reasonsOf(kScripts[3][1], "Modular").isEmpty());
    EXPECT_TRUE(reasonsOf(kScripts[4][1], "Graft").isEmpty());
    EXPECT_TRUE(reasonsOf(kScripts[5][1], "Graft").isEmpty());
    EXPECT_FALSE(reasonsOf("Name:Odd\nManaCost:2\nTypes:Creature Elf\nPT:0/0\nK:Graft:X\n", "Graft").isEmpty());
    const rules::CardScript wander = rules::CardScript::parse(QString::fromUtf8(kScripts[3][1]));
    EXPECT_EQ(wander.faces[0].svars.value(QStringLiteral("SunburstCount")), QStringLiteral("Count$Converge"));
    EXPECT_EQ(wander.faces[0].svars.value(QStringLiteral("ModularCount")),
              QStringLiteral("TriggeredCard$CardCounters.P1P1"));
    for (const char *text : {kScripts[2][1], kScripts[3][1], kScripts[4][1], kScripts[5][1]}) {
        const rules::CardScript script = rules::CardScript::parse(QString::fromUtf8(text));
        const rules::FaceSupport support = rules::checkSupport(script.faces[0]);
        for (const auto &ability : support.abilities) {
            EXPECT_TRUE(ability.supported)
                << ability.source.toStdString() << " " << ability.reasons.join(",").toStdString() << " in " << text;
        }
    }
}

TEST_F(ModularGraftTest, ModularMovesItsCountersToATargetArtifactCreatureAndUndoes)
{
    Server_Card *golem = put(players[0], "Test Golem");
    Server_Card *recomb = put(players[0], "Test Recombiner");
    ASSERT_NE(golem, nullptr);
    ASSERT_NE(recomb, nullptr);
    EXPECT_EQ(p1p1(recomb), 3);
    move(players[0], recomb, ZoneNames::GRAVE);
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    Command_CreateArrow arrow;
    arrow.set_start_player_id(players[0]->getPlayerId());
    arrow.set_start_zone(ZoneNames::STACK);
    arrow.set_start_card_id(offer->getId());
    arrow.set_target_player_id(players[0]->getPlayerId());
    arrow.set_target_zone(ZoneNames::TABLE);
    arrow.set_target_card_id(golem->getId());
    GameEventStorage arrowGes;
    ASSERT_EQ(players[0]->cmdCreateArrow(arrow, rc, arrowGes), Response::RespOk);
    Command_ResolveCard cmd;
    cmd.set_card_id(offer->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdResolveCard(cmd, rc, ges), Response::RespOk);
    EXPECT_EQ(p1p1(golem), 3);
    Command_UndoResolve undo;
    GameEventStorage undoGes;
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, rc, undoGes), Response::RespOk);
    EXPECT_EQ(p1p1(golem), 0);
}

TEST_F(ModularGraftTest, ModularDyingWithNoCountersResolvesAsZero)
{
    Server_Card *golem = put(players[0], "Test Golem");
    Server_Card *recomb = put(players[0], "Test Recombiner");
    ASSERT_NE(golem, nullptr);
    ASSERT_NE(recomb, nullptr);
    ASSERT_TRUE(recomb->setCounterByType(QStringLiteral("P1P1"), 0));
    move(players[0], recomb, ZoneNames::GRAVE);
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    Command_CreateArrow arrow;
    arrow.set_start_player_id(players[0]->getPlayerId());
    arrow.set_start_zone(ZoneNames::STACK);
    arrow.set_start_card_id(offer->getId());
    arrow.set_target_player_id(players[0]->getPlayerId());
    arrow.set_target_zone(ZoneNames::TABLE);
    arrow.set_target_card_id(golem->getId());
    GameEventStorage arrowGes;
    ASSERT_EQ(players[0]->cmdCreateArrow(arrow, rc, arrowGes), Response::RespOk);
    Command_ResolveCard cmd;
    cmd.set_card_id(offer->getId());
    GameEventStorage ges;
    EXPECT_EQ(players[0]->cmdResolveCard(cmd, rc, ges), Response::RespOk);
    EXPECT_EQ(p1p1(golem), 0);
}

TEST_F(ModularGraftTest, GraftMovesOneCounterOntoAnyOtherEnteringCreatureWhenAccepted)
{
    Server_Card *spider = put(players[0], "Test Spider");
    ASSERT_NE(spider, nullptr);
    EXPECT_EQ(p1p1(spider), 2);
    Server_Card *bear = put(players[1], "Test Bear"); // an opponent's creature too
    ASSERT_NE(bear, nullptr);
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    Command_ResolveCard cmd;
    cmd.set_card_id(offer->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdResolveCard(cmd, rc, ges), Response::RespOk);
    EXPECT_EQ(p1p1(spider), 1);
    EXPECT_EQ(p1p1(bear), 1);
    Command_UndoResolve undo;
    GameEventStorage undoGes;
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, rc, undoGes), Response::RespOk);
    EXPECT_EQ(p1p1(spider), 2);
    EXPECT_EQ(p1p1(bear), 0);
}

TEST_F(ModularGraftTest, GraftDeclinedMovesNothing)
{
    Server_Card *spider = put(players[0], "Test Spider");
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_NE(spider, nullptr);
    ASSERT_NE(bear, nullptr);
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    move(players[0], offer, ZoneNames::GRAVE); // moving the offer away declines the "may"
    EXPECT_EQ(offerOn(players[0]), nullptr);
    EXPECT_EQ(p1p1(spider), 2);
    EXPECT_EQ(p1p1(bear), 0);
}

TEST_F(ModularGraftTest, GraftOnALandEntersWithACounterAndMovesIt)
{
    Server_Card *land = put(players[0], "Test Reborn");
    ASSERT_NE(land, nullptr);
    EXPECT_EQ(p1p1(land), 1);
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_NE(bear, nullptr);
    EXPECT_NE(offerOn(players[0]), nullptr);
}
