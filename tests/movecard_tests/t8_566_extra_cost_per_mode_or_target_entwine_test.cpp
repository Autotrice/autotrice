/** @file t8_566_extra_cost_per_mode_or_target_entwine_test.cpp
 *  @brief 20: the extra cost per mode or target of Entwine, Escalate and Strive: the modes chosen at cast price
 *         the spell, a target count prices Strive, and the pick part of a non-mana Escalate asks for as many
 *         cards as extra modes. Uses made-up scripts only.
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
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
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
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"swamp", "Name:Swamp\nTypes:Basic Land Swamp\n"},
    {"island", "Name:Island\nTypes:Basic Land Island\n"},
    // Solar Tide shape: entwine a two-mode Charm; picking all modes costs {2} more.
    {"entwine_tide",
     "Name:Test Entwine Tide\nManaCost:2 W\nTypes:Sorcery\nK:Entwine:2\n"
     "A:SP$ Charm | Choices$ DBWipeCreatures,DBWipeLands\n"
     "SVar:DBWipeCreatures:DB$ DestroyAll | ValidCards$ Creature | SpellDescription$ Destroy all creatures.\n"
     "SVar:DBWipeLands:DB$ DestroyAll | ValidCards$ Land | SpellDescription$ Destroy all lands.\n"},
    // Collective Brutality shape: escalate a mana cost for each mode after the first.
    {"escalate_drain", "Name:Test Escalate Drain\nManaCost:1 B\nTypes:Sorcery\nK:Escalate:1 B\n"
                       "A:SP$ Charm | Choices$ DBLose,DBDraw,DBGain | MinCharmNum$ 1 | CharmNum$ 3\n"
                       "SVar:DBLose:DB$ LoseLife | Defined$ Player.Opponent | LifeAmount$ 2 | SpellDescription$ An "
                       "opponent loses 2 life.\n"
                       "SVar:DBDraw:DB$ Draw | NumCards$ 1 | SpellDescription$ Draw a card.\n"
                       "SVar:DBGain:DB$ GainLife | LifeAmount$ 1 | SpellDescription$ Gain 1 life.\n"},
    // Collective Brutality's escalate is a discard: the pick count is one per mode beyond the first.
    {"escalate_discard", "Name:Test Escalate Discard\nManaCost:B\nTypes:Sorcery\nK:Escalate:Discard<1/Card>\n"
                         "A:SP$ Charm | Choices$ DBLose,DBDraw,DBGain | MinCharmNum$ 1 | CharmNum$ 3\n"
                         "SVar:DBLose:DB$ LoseLife | Defined$ Player.Opponent | LifeAmount$ 1 | SpellDescription$ An "
                         "opponent loses 1 life.\n"
                         "SVar:DBDraw:DB$ Draw | NumCards$ 1 | SpellDescription$ Draw a card.\n"
                         "SVar:DBGain:DB$ GainLife | LifeAmount$ 1 | SpellDescription$ Gain 1 life.\n"},
    // Aerial Formation shape: strive charges {2}{U} for each target beyond the first.
    {"strive_darts", "Name:Test Strive Darts\nManaCost:U\nTypes:Instant\nK:Strive:2 U\n"
                     "A:SP$ Tap | ValidTgts$ Creature | TargetMin$ 1 | TargetMax$ 3\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Entwine Tide", "Test Escalate Drain", "Test Escalate Discard", "Test Strive Darts"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 12; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 8; ++i) {
        deck.addCard("Forest", "main");
        deck.addCard("Swamp", "main");
        deck.addCard("Island", "main");
    }
    return deck.writeToString_Native().toStdString();
}

struct Paid
{
    Response::ResponseCode code = Response::RespInternalError;
    Response_PayCost response;
    bool hasResponse = false;

    bool hasReason(const char *codeName) const
    {
        for (const std::string &r : response.reasons()) {
            if (r == codeName) {
                return true;
            }
        }
        return false;
    }

    bool hasIssueContaining(const char *text) const
    {
        for (const std::string &i : response.issues()) {
            if (QString::fromStdString(i).contains(QLatin1String(text))) {
                return true;
            }
        }
        return false;
    }
};

struct Pay
{
    bool preview = false;
    bool hasPayment = false;
    int w = 0, u = 0, b = 0, r = 0, g = 0, c = 0;
    QList<int> sources;
};

Event_PromptRequest requestOf(const GameEventStorage &ges)
{
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_PromptRequest::ext) &&
            !item->getRecipients().testFlag(GameEventStorageItem::SendToOthers)) {
            return event.GetExtension(Event_PromptRequest::ext);
        }
    }
    return {};
}

QString refusalOf(const GameEventStorage &ges)
{
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext)) {
            const auto &n = event.GetExtension(Event_GameLogNotice::ext);
            if (n.notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                return QString::fromStdString(n.reason());
            }
        }
    }
    return {};
}

class ExtraCostPerModeOrTargetTest : public ::testing::Test
{
protected:
    QuietRng testRng;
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

    void startGame()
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
                          .automateCardEffects = true};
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
        game->setActivePhase(3); // first main phase so sorcery-speed casts are allowed
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            if (qstrcmp(from, to) == 0) {
                continue; // already in the target zone: take another copy from the other one
            }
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

    Server_Card *castFromHand(Server_Player *player, const QString &name, GameEventStorage &ges)
    {
        Server_Card *inHand = nullptr;
        for (Server_Card *c : zone(player, ZoneNames::HAND)->getCards()) {
            if (c->getName() == name) {
                inHand = c;
                break;
            }
        }
        if (!inHand) {
            inHand = put(player, name, ZoneNames::HAND);
        }
        EXPECT_NE(inHand, nullptr);
        if (!inHand) {
            return nullptr;
        }
        Server_CardZone *stack = zone(player, ZoneNames::STACK);
        const QList<Server_Card *> before = stack->getCards();
        CardToMove move;
        move.set_card_id(inHand->getId());
        EXPECT_EQ(player->moveCard(ges, zone(player, ZoneNames::HAND), {&move}, stack, stack->getCards().size(), 0),
                  Response::RespOk);
        game->openCastChoices(ges);
        for (Server_Card *c : stack->getCards()) {
            if (!before.contains(c)) {
                return c;
            }
        }
        ADD_FAILURE() << "cast card not on stack";
        return nullptr;
    }

    static Response::ResponseCode
    answer(Server_Player *player, uint32_t promptId, const QList<unsigned> &options, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        for (unsigned opt : options) {
            cmd.add_option(opt);
        }
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    static Paid pay(Server_Player *player, const Server_Card *spell, GameEventStorage &ges, const Pay &p = {})
    {
        Command_PayCost cmd;
        cmd.set_card_id(spell ? spell->getId() : 12345);
        cmd.set_preview(p.preview);
        if (p.hasPayment) {
            auto *m = cmd.mutable_payment();
            m->set_w(p.w);
            m->set_u(p.u);
            m->set_b(p.b);
            m->set_r(p.r);
            m->set_g(p.g);
            m->set_c(p.c);
        }
        for (int id : p.sources) {
            auto *s = cmd.add_sources();
            s->set_card_id(id);
        }
        ResponseContainer rc(0);
        Paid out;
        out.code = player->cmdPayCost(cmd, rc, ges);
        if (auto *re = dynamic_cast<Response_PayCost *>(rc.getResponseExtension())) {
            out.response = *re;
            out.hasResponse = true;
        }
        return out;
    }

    static void arrowToCard(Server_Player *player, const Server_Card *from, const Server_Card *to)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(from->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(from->getId());
        cmd.set_target_player_id(to->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(to->getZone()->getName().toStdString());
        cmd.set_target_card_id(to->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(player->cmdCreateArrow(cmd, rc, ges), Response::RespOk);
    }

    static int pool(Server_Player *player, const QString &name)
    {
        for (const Server_Counter *c : player->getCounters()) {
            if (c->getName() == name) {
                return c->getCount();
            }
        }
        return -1;
    }

    static void setPool(Server_Player *player, int w, int u, int b, int r, int g, int c = 0)
    {
        const QMap<QString, int> values{{"w", w}, {"u", u}, {"b", b}, {"r", r}, {"g", g}, {"x", c}};
        for (Server_Counter *cnt : player->getCounters()) {
            if (values.contains(cnt->getName())) {
                cnt->setCount(values.value(cnt->getName()));
            }
        }
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoMana(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoMana cmd;
        ResponseContainer rc(0);
        return player->cmdUndoMana(cmd, rc, ges);
    }
};

TEST_F(ExtraCostPerModeOrTargetTest, EntwineOffersAllModesAndChargesTheEntwineCost)
{
    startGame();
    Server_Player *p = players[0];
    Server_Player *opp = players[1];

    GameEventStorage castGes;
    Server_Card *spell = castFromHand(p, "Test Entwine Tide", castGes);
    ASSERT_NE(spell, nullptr);
    const Event_PromptRequest ask = requestOf(castGes);
    ASSERT_EQ(ask.prompt().kind(), ServerInfo_Prompt::PICK_MODE);
    ASSERT_EQ(ask.prompt().options_size(), 3); // the two modes plus "all modes (entwine)"
    EXPECT_TRUE(QString::fromStdString(ask.prompt().options(2).label()).contains("entwine"));

    GameEventStorage ansGes;
    ASSERT_EQ(answer(p, ask.prompt().prompt_id(), {2}, ansGes), Response::RespOk);
    ASSERT_TRUE(spell->getCastModesChosen());
    EXPECT_TRUE(spell->getCastModes().contains("DBWipeCreatures"));
    EXPECT_TRUE(spell->getCastModes().contains("DBWipeLands"));

    // 2 W plus the entwine {2}.
    setPool(p, 1, 0, 0, 0, 4);
    GameEventStorage payGes;
    const Paid paid = pay(p, spell, payGes);
    ASSERT_TRUE(paid.hasResponse);
    EXPECT_TRUE(paid.response.paid()) << paid.response.DebugString();
    EXPECT_EQ(paid.response.cost(), "2 W 2");
    EXPECT_EQ(pool(p, "w") + pool(p, "g"), 0);

    Server_Card *bear = put(opp, "Test Bear");
    ASSERT_NE(bear, nullptr);
    Server_Card *forest = put(p, "Forest");
    ASSERT_NE(forest, nullptr);

    GameEventStorage resGes;
    ASSERT_EQ(resolve(p, spell, resGes), Response::RespOk) << refusalOf(resGes).toStdString();
    EXPECT_TRUE(zone(opp, ZoneNames::TABLE)->getCards().isEmpty()); // all creatures are gone
    EXPECT_TRUE(zone(p, ZoneNames::TABLE)->getCards().isEmpty());   // all lands are gone
}

TEST_F(ExtraCostPerModeOrTargetTest, EntwineIsNotChargedForASingleMode)
{
    startGame();
    Server_Player *p = players[0];

    GameEventStorage castGes;
    Server_Card *spell = castFromHand(p, "Test Entwine Tide", castGes);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ansGes;
    ASSERT_EQ(answer(p, requestOf(castGes).prompt().prompt_id(), {0}, ansGes), Response::RespOk);
    ASSERT_TRUE(spell->getCastModesChosen());
    EXPECT_EQ(spell->getCastModes(), QStringList{"DBWipeCreatures"});

    setPool(p, 1, 0, 0, 0, 2);
    GameEventStorage payGes;
    const Paid paid = pay(p, spell, payGes);
    ASSERT_TRUE(paid.hasResponse);
    EXPECT_TRUE(paid.response.paid()) << paid.response.DebugString();
    EXPECT_EQ(paid.response.cost(), "2 W");
    EXPECT_EQ(pool(p, "w") + pool(p, "g"), 0);

    // The whole payment (the mode's cost included) is one undo unit.
    GameEventStorage undoGes;
    ASSERT_EQ(undoMana(p, undoGes), Response::RespOk);
    EXPECT_EQ(pool(p, "w") + pool(p, "g"), 3);
}

TEST_F(ExtraCostPerModeOrTargetTest, EscalateChargesOncePerModeBeyondTheFirst)
{
    startGame();
    Server_Player *p = players[0];
    Server_Player *opp = players[1];

    GameEventStorage castGes;
    Server_Card *spell = castFromHand(p, "Test Escalate Drain", castGes);
    ASSERT_NE(spell, nullptr);
    const Event_PromptRequest ask = requestOf(castGes);
    ASSERT_EQ(ask.prompt().kind(), ServerInfo_Prompt::PICK_MODE);
    ASSERT_EQ(ask.prompt().max(), 3u);

    GameEventStorage ansGes;
    ASSERT_EQ(answer(p, ask.prompt().prompt_id(), {0, 1, 2}, ansGes), Response::RespOk);
    ASSERT_EQ(spell->getCastModes().size(), 3);

    // 1 B plus two escalate {1 B}: six black mana in all.
    setPool(p, 0, 0, 6, 0, 0);
    GameEventStorage payGes;
    const Paid paid = pay(p, spell, payGes);
    ASSERT_TRUE(paid.hasResponse);
    EXPECT_TRUE(paid.response.paid()) << paid.response.DebugString();
    EXPECT_EQ(paid.response.cost(), "1 B 1 B 1 B");
    EXPECT_EQ(pool(p, "b"), 0);

    const int oppLife = opp->getLifeTotal();
    const int ownLife = p->getLifeTotal();
    const int handBefore = zone(p, ZoneNames::HAND)->getCards().size();
    GameEventStorage resGes;
    ASSERT_EQ(resolve(p, spell, resGes), Response::RespOk) << refusalOf(resGes).toStdString();
    EXPECT_EQ(opp->getLifeTotal(), oppLife - 2);
    EXPECT_EQ(zone(p, ZoneNames::HAND)->getCards().size(), handBefore + 1); // draw, then gain is no hand change
    EXPECT_EQ(p->getLifeTotal(), ownLife + 1);
}

TEST_F(ExtraCostPerModeOrTargetTest, NonManaEscalateAsksForOneCardPerExtraMode)
{
    startGame();
    Server_Player *p = players[0];
    for (int i = 0; i < 3; ++i) {
        ASSERT_NE(put(p, "Test Bear", ZoneNames::HAND), nullptr); // cards to discard
    }

    GameEventStorage castGes;
    Server_Card *spell = castFromHand(p, "Test Escalate Discard", castGes);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ansGes;
    ASSERT_EQ(answer(p, requestOf(castGes).prompt().prompt_id(), {0, 1, 2}, ansGes), Response::RespOk);
    ASSERT_EQ(spell->getCastModes().size(), 3);

    setPool(p, 0, 0, 1, 0, 0);
    const int handBefore = zone(p, ZoneNames::HAND)->getCards().size();
    const int graveBefore = zone(p, ZoneNames::GRAVE)->getCards().size();
    ASSERT_GE(handBefore, 2);
    GameEventStorage payGes;
    const Paid paid = pay(p, spell, payGes);
    ASSERT_TRUE(paid.hasResponse);
    EXPECT_FALSE(paid.response.paid());

    // The discard is one pick of two cards (two extra modes), not two picks of one.
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr) << paid.response.DebugString();
    EXPECT_EQ(pending->spec.min, 2u);
    EXPECT_EQ(pending->spec.max, 2u);
    GameEventStorage pickGes;
    ASSERT_EQ(answer(p, pending->promptId, {0, 1}, pickGes), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(zone(p, ZoneNames::HAND)->getCards().size(), handBefore - 2);
    EXPECT_EQ(zone(p, ZoneNames::GRAVE)->getCards().size(), graveBefore + 2);
    EXPECT_EQ(pool(p, "b"), 0);
}

TEST_F(ExtraCostPerModeOrTargetTest, StriveChargesPerTargetBeyondTheFirst)
{
    startGame();
    Server_Player *p = players[0];
    Server_Player *opp = players[1];

    GameEventStorage castGes;
    Server_Card *spell = castFromHand(p, "Test Strive Darts", castGes);
    ASSERT_NE(spell, nullptr);

    // No arrows yet: the target count is unknown, so the printed cost is not charged.
    setPool(p, 0, 3, 0, 0, 4);
    GameEventStorage earlyGes;
    const Paid early = pay(p, spell, earlyGes);
    ASSERT_TRUE(early.hasResponse);
    EXPECT_FALSE(early.response.paid());
    EXPECT_TRUE(early.hasIssueContaining("targets first"));

    QList<Server_Card *> creatures;
    for (int i = 0; i < 3; ++i) {
        Server_Card *bear = put(opp, "Test Bear");
        ASSERT_NE(bear, nullptr);
        creatures.append(bear);
        arrowToCard(p, spell, bear);
    }

    // U plus {2}{U} twice.
    GameEventStorage payGes;
    const Paid paid = pay(p, spell, payGes);
    ASSERT_TRUE(paid.hasResponse);
    EXPECT_TRUE(paid.response.paid()) << paid.response.DebugString();
    EXPECT_EQ(paid.response.cost(), "U 2 U 2 U");
    EXPECT_EQ(pool(p, "u") + pool(p, "g"), 0);

    GameEventStorage resGes;
    ASSERT_EQ(resolve(p, spell, resGes), Response::RespOk) << refusalOf(resGes).toStdString();
    for (Server_Card *bear : creatures) {
        EXPECT_TRUE(bear->getTapped());
    }
}

} // namespace
