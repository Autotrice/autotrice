/** @file spree_modecost_test.cpp
 *  @brief W22-15: Spree / Tiered ModeCost$ payment, cast-time modal selection, and undo.
 *         Uses made-up scripts only.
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
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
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

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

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
    {"token", "Name:Test Token\nManaCost:no cost\nTypes:Creature Elemental\nPT:1/1\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"island", "Name:Island\nTypes:Basic Land Island\n"},
    {"swamp", "Name:Swamp\nTypes:Basic Land Swamp\n"},
    {"reducer", "Name:Test Sorcery Reducer\nManaCost:1\nTypes:Artifact\n"
                "S:Mode$ ReduceCost | ValidCard$ Card | Type$ Spell | Activator$ You | Amount$ 1\n"},
    {"spree_twin", "Name:Test Spree Wild\nManaCost:1 G\nTypes:Sorcery\nK:Spree\n"
                   "A:SP$ Charm | Choices$ DBRamp,DBToken | MinCharmNum$ 1 | CharmNum$ 2\n"
                   "SVar:DBRamp:DB$ ChangeZone | ModeCost$ 1 | Origin$ Library | Destination$ Battlefield | "
                   "ChangeType$ Land.Basic | ChangeNum$ 1 | SpellDescription$ Search for a basic land.\n"
                   "SVar:DBToken:DB$ Token | ModeCost$ 3 | TokenScript$ g_x_x_elemental | TokenPower$ X | "
                   "TokenToughness$ X | TokenOwner$ You | SpellDescription$ Create an X/X Elemental.\n"
                   "SVar:X:Count$Valid Land.YouCtrl\n"},
    {"spree_tgt",
     "Name:Test Spree Glamer\nManaCost:W\nTypes:Instant\nK:Spree\n"
     "A:SP$ Charm | Choices$ DBBounce,DBKill | MinCharmNum$ 1 | CharmNum$ 2\n"
     "SVar:DBBounce:DB$ ChangeZone | ModeCost$ 1 | Origin$ Battlefield | Destination$ Hand | "
     "ValidTgts$ Creature.!token | SpellDescription$ Return target nontoken creature.\n"
     "SVar:DBKill:DB$ Destroy | ModeCost$ 2 | ValidTgts$ Creature | SpellDescription$ Destroy target creature.\n"},
    {"tiered_magic",
     "Name:Test Tiered Magic\nManaCost:1 U\nTypes:Instant\nK:Tiered\n"
     "A:SP$ Charm | Choices$ DBFree,DBMid,DBBig\n"
     "SVar:DBFree:DB$ Draw | PrecostDesc$ Mild | ModeCost$ 0 | NumCards$ 1 | SpellDescription$ Draw a card.\n"
     "SVar:DBMid:DB$ Draw | PrecostDesc$ Medium | ModeCost$ 2 | NumCards$ 2 | SpellDescription$ Draw two cards.\n"
     "SVar:DBBig:DB$ Draw | PrecostDesc$ Heavy | ModeCost$ 4 U | NumCards$ 3 | SpellDescription$ Draw three cards.\n"},
    {"spree_black",
     "Name:Test Spree Black\nManaCost:B\nTypes:Sorcery\nK:Spree\n"
     "A:SP$ Charm | Choices$ DBDraw,DBLife | MinCharmNum$ 1 | CharmNum$ 2\n"
     "SVar:DBDraw:DB$ Draw | ModeCost$ B B | NumCards$ 3 | ValidTgts$ Player | SpellDescription$ Draw 3.\n"
     "SVar:DBLife:DB$ GainLife | ModeCost$ 2 | LifeAmount$ 4 | SpellDescription$ Gain 4 life.\n"},
    {"spree_alt",
     "Name:Test Spree Alt\nManaCost:3 R\nTypes:Instant\nK:Spree\n"
     "S:Mode$ AlternativeCost | ValidSA$ Spell.Self | EffectZone$ All | Cost$ 0\n"
     "A:SP$ Charm | Choices$ DBPing,DBDraw | MinCharmNum$ 1 | CharmNum$ 2\n"
     "SVar:DBPing:DB$ DealDamage | ModeCost$ 2 | ValidTgts$ Player | NumDmg$ 2 | SpellDescription$ Deal 2.\n"
     "SVar:DBDraw:DB$ Draw | ModeCost$ 1 | NumCards$ 1 | SpellDescription$ Draw 1.\n"},
    {"spree_repeat", "Name:Test Spree Repeat\nManaCost:R\nTypes:Sorcery\nK:Spree\n"
                     "A:SP$ Charm | Choices$ DBPing,DBDraw | MinCharmNum$ 1 | CharmNum$ 2 | CanRepeatModes$ True\n"
                     "SVar:DBPing:DB$ LoseLife | ModeCost$ 1 | Defined$ Opponent | LifeAmount$ 2 | SpellDescription$ "
                     "Opponent loses 2.\n"
                     "SVar:DBDraw:DB$ Draw | ModeCost$ 2 | NumCards$ 1 | SpellDescription$ Draw 1.\n"},
    {"spree_bad", "Name:Test Spree Bad\nManaCost:1\nTypes:Sorcery\nK:Spree\n"
                  "A:SP$ Charm | Choices$ DBBad | MinCharmNum$ 1 | CharmNum$ 1\n"
                  "SVar:DBBad:DB$ Draw | ModeCost$ X | NumCards$ 1 | SpellDescription$ Draw.\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Sorcery Reducer", "Test Spree Wild", "Test Spree Glamer", "Test Tiered Magic", "Test Tiered Magic",
          "Test Spree Black", "Test Spree Alt", "Test Spree Repeat", "Test Spree Bad"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Forest", "main");
        deck.addCard("Island", "main");
        deck.addCard("Swamp", "main");
    }
    for (int i = 0; i < 15; ++i) {
        deck.addCard("Test Bear", "main");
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
    bool altCost = false;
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

class SpreeModecostTest : public ::testing::Test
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
        server.library.addTokenScript(
            "g_x_x_elemental",
            "Name:Elemental Token\nManaCost:no cost\nColors:green\nTypes:Creature Elemental\nPT:0/0\n");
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
        game->setActivePhase(3); // first main phase so sorcery-speed casts are allowed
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

    static Server_Card *makeToken(Server_Player *player, const QString &name)
    {
        Command_CreateToken token;
        token.set_zone(ZoneNames::TABLE);
        token.set_card_name(name.toStdString());
        token.set_pt("1/1");
        token.set_destroy_on_zone_change(true);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->cmdCreateToken(token, rc, ges), Response::RespOk);
        for (Server_Card *c : zone(player, ZoneNames::TABLE)->getCards()) {
            if (c->getName() == name) {
                return c;
            }
        }
        ADD_FAILURE() << "no token created";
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

    static Response::ResponseCode cancelPrompt(Server_Player *player, uint32_t promptId, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        cmd.set_cancel(true);
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    static Paid pay(Server_Player *player, const Server_Card *spell, GameEventStorage &ges, const Pay &p = {})
    {
        Command_PayCost cmd;
        cmd.set_card_id(spell ? spell->getId() : 12345);
        cmd.set_preview(p.preview);
        cmd.set_alt_cost(p.altCost);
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

    static void arrowToPlayer(Server_Player *player, const Server_Card *from, const Server_Player *to)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(from->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(from->getId());
        cmd.set_target_player_id(to->getPlayerId());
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

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }
};

TEST_F(SpreeModecostTest, SpreeCastModesMustBeChosenBeforePayAndBothModesChargeAndResolve)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *forest = put(p, "Forest", ZoneNames::TABLE);
    ASSERT_NE(forest, nullptr);

    GameEventStorage castGes;
    Server_Card *spell = castFromHand(p, "Test Spree Wild", castGes);
    ASSERT_NE(spell, nullptr);

    const Event_PromptRequest ask = requestOf(castGes);
    ASSERT_EQ(ask.prompt().kind(), ServerInfo_Prompt::PICK_MODE);
    ASSERT_EQ(ask.prompt().options_size(), 2);
    EXPECT_EQ(ask.prompt().min(), 1u);
    EXPECT_EQ(ask.prompt().max(), 2u);
    EXPECT_TRUE(QString::fromStdString(ask.prompt().options(0).label()).contains("1"));
    EXPECT_TRUE(QString::fromStdString(ask.prompt().options(1).label()).contains("3"));

    // Paying before modes are chosen stays unsupported with cost:modes.
    setPool(p, 0, 0, 0, 0, 6);
    GameEventStorage earlyPayGes;
    const Paid earlyPay = pay(p, spell, earlyPayGes);
    ASSERT_TRUE(earlyPay.hasResponse);
    EXPECT_EQ(earlyPay.response.status(), Response_PayCost::UNSUPPORTED);
    EXPECT_FALSE(earlyPay.response.paid());
    EXPECT_TRUE(earlyPay.hasReason("cost:modes"));
    EXPECT_TRUE(earlyPay.hasIssueContaining("modes first"));
    EXPECT_EQ(pool(p, "g"), 6);

    // Resolving before modes are chosen is refused.
    GameEventStorage earlyResolveGes;
    EXPECT_NE(resolve(p, spell, earlyResolveGes), Response::RespOk);
    EXPECT_TRUE(refusalOf(earlyResolveGes).contains("modes first"));

    // Choose both modes (+1 and +3 -> total 5 G).
    GameEventStorage ansGes;
    ASSERT_EQ(answer(p, ask.prompt().prompt_id(), {0, 1}, ansGes), Response::RespOk);
    ASSERT_TRUE(spell->getCastModesChosen());
    EXPECT_EQ(spell->getCastModes(), (QStringList{"DBRamp", "DBToken"}));

    // Preview with only 4 G is short by 2 (total cost is 5 G).
    setPool(p, 0, 0, 0, 0, 4);
    GameEventStorage previewGes;
    const Paid preview = pay(p, spell, previewGes, Pay{.preview = true});
    ASSERT_TRUE(preview.hasResponse);
    EXPECT_EQ(preview.response.status(), Response_PayCost::INSUFFICIENT);
    EXPECT_EQ(preview.response.cost(), "5 G");
    EXPECT_EQ(preview.response.shortfall(), 2);
    EXPECT_FALSE(preview.response.paid());

    // Pay 5 G from pool + tap Forest for the 6th G.
    setPool(p, 0, 0, 0, 0, 5);
    GameEventStorage payGes;
    const Paid paid = pay(p, spell, payGes, Pay{.sources = {forest->getId()}});
    ASSERT_TRUE(paid.hasResponse);
    EXPECT_TRUE(paid.response.paid());
    EXPECT_EQ(paid.response.cost(), "5 G");
    EXPECT_EQ(pool(p, "g"), 0);
    EXPECT_TRUE(forest->getTapped());

    // Resolve: DBRamp asks which basic land to put onto the battlefield (now 2 lands), then DBToken makes an X/X (X =
    // lands when resolved) Elemental.
    const int landsBefore = zone(p, ZoneNames::TABLE)->getCards().size();
    GameEventStorage resGes;
    ASSERT_EQ(resolve(p, spell, resGes), Response::RespOk) << refusalOf(resGes).toStdString();
    const Event_PromptRequest rampAsk = requestOf(resGes);
    ASSERT_EQ(rampAsk.prompt().kind(), ServerInfo_Prompt::PICK_CARDS);
    GameEventStorage rampAnsGes;
    ASSERT_EQ(answer(p, rampAsk.prompt().prompt_id(), {0}, rampAnsGes), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(zone(p, ZoneNames::TABLE)->getCards().size(), landsBefore + 2);
    bool foundToken = false;
    for (const Server_Card *c : zone(p, ZoneNames::TABLE)->getCards()) {
        if (c->getName() == "Elemental Token") {
            foundToken = true;
            EXPECT_EQ(c->getPT(), "1/1");
        }
    }
    EXPECT_TRUE(foundToken);
}

TEST_F(SpreeModecostTest, SpreeSingleModeOnlyChargesSelectedModeCost)
{
    startGame();
    Server_Player *p = players[0];

    GameEventStorage castGes;
    Server_Card *spell = castFromHand(p, "Test Spree Wild", castGes);
    ASSERT_NE(spell, nullptr);
    const Event_PromptRequest ask = requestOf(castGes);
    GameEventStorage ansGes;
    ASSERT_EQ(answer(p, ask.prompt().prompt_id(), {0}, ansGes), Response::RespOk);

    // DBRamp only: 1 G + 1 = 2 G (3 total). Leaving 1 G unused in a 4 G pool proves DBToken (+3) wasn't charged.
    setPool(p, 0, 0, 0, 0, 4);
    GameEventStorage payGes;
    const Paid paid = pay(p, spell, payGes);
    ASSERT_TRUE(paid.hasResponse);
    EXPECT_TRUE(paid.response.paid());
    EXPECT_EQ(paid.response.cost(), "2 G");
    EXPECT_EQ(pool(p, "g"), 1);

    const int landsBefore = zone(p, ZoneNames::TABLE)->getCards().size();
    GameEventStorage resGes;
    ASSERT_EQ(resolve(p, spell, resGes), Response::RespOk) << refusalOf(resGes).toStdString();
    const Event_PromptRequest rampAsk = requestOf(resGes);
    ASSERT_EQ(rampAsk.prompt().kind(), ServerInfo_Prompt::PICK_CARDS);
    GameEventStorage rampAnsGes;
    ASSERT_EQ(answer(p, rampAsk.prompt().prompt_id(), {0}, rampAnsGes), Response::RespOk);
    EXPECT_EQ(zone(p, ZoneNames::TABLE)->getCards().size(), landsBefore + 1); // no token created
}

TEST_F(SpreeModecostTest, TieredZeroAndColoredModeCosts)
{
    startGame();
    Server_Player *p = players[0];

    // Mode 0 (ModeCost$ 0): cost stays 1 U.
    GameEventStorage cast1;
    Server_Card *spell1 = castFromHand(p, "Test Tiered Magic", cast1);
    ASSERT_NE(spell1, nullptr);
    const Event_PromptRequest ask1 = requestOf(cast1);
    ASSERT_EQ(ask1.prompt().min(), 1u);
    ASSERT_EQ(ask1.prompt().max(), 1u);
    EXPECT_TRUE(QString::fromStdString(ask1.prompt().options(0).label()).contains("Mild"));

    GameEventStorage ans1;
    ASSERT_EQ(answer(p, ask1.prompt().prompt_id(), {0}, ans1), Response::RespOk);
    setPool(p, 1, 1, 0, 0, 0);
    GameEventStorage pay1Ges;
    const Paid pay1 = pay(p, spell1, pay1Ges);
    ASSERT_TRUE(pay1.hasResponse);
    EXPECT_TRUE(pay1.response.paid());
    EXPECT_EQ(pay1.response.cost(), "1 U");
    EXPECT_EQ(pool(p, "w") + pool(p, "u"), 0);

    const int handBefore1 = zone(p, ZoneNames::HAND)->getCards().size();
    GameEventStorage res1;
    ASSERT_EQ(resolve(p, spell1, res1), Response::RespOk) << refusalOf(res1).toStdString();
    EXPECT_EQ(zone(p, ZoneNames::HAND)->getCards().size(), handBefore1 + 1);

    // Mode 2 (ModeCost$ 4 U): total cost is 5 U U.
    GameEventStorage cast2;
    Server_Card *spell2 = castFromHand(p, "Test Tiered Magic", cast2);
    ASSERT_NE(spell2, nullptr);
    GameEventStorage ans2;
    ASSERT_EQ(answer(p, requestOf(cast2).prompt().prompt_id(), {2}, ans2), Response::RespOk);

    setPool(p, 6, 1, 0, 0, 0); // missing 1 U
    GameEventStorage shortGes;
    const Paid shortPay = pay(p, spell2, shortGes);
    EXPECT_EQ(shortPay.response.status(), Response_PayCost::INSUFFICIENT);
    EXPECT_EQ(shortPay.response.cost(), "5 U U");

    setPool(p, 5, 2, 0, 0, 0);
    GameEventStorage pay2Ges;
    const Paid pay2 = pay(p, spell2, pay2Ges);
    ASSERT_TRUE(pay2.response.paid());
    EXPECT_EQ(pool(p, "w") + pool(p, "u"), 0);

    const int handBefore2 = zone(p, ZoneNames::HAND)->getCards().size();
    GameEventStorage res2;
    ASSERT_EQ(resolve(p, spell2, res2), Response::RespOk) << refusalOf(res2).toStdString();
    EXPECT_EQ(zone(p, ZoneNames::HAND)->getCards().size(), handBefore2 + 3);
}

TEST_F(SpreeModecostTest, SpreeFiltersIllegalModeTargetsAndEnforcesChosenTargets)
{
    startGame();
    Server_Player *p = players[0];
    Server_Player *opp = players[1];

    // Only a token creature exists: DBBounce (Creature.!token) has no target, so only DBKill (ModeCost$ 2) is legal.
    Server_Card *token = makeToken(opp, "Test Token");
    ASSERT_NE(token, nullptr);

    GameEventStorage castGes;
    Server_Card *spell = castFromHand(p, "Test Spree Glamer", castGes);
    ASSERT_NE(spell, nullptr);
    const Event_PromptRequest ask = requestOf(castGes);
    ASSERT_EQ(ask.prompt().options_size(), 1);
    EXPECT_EQ(ask.prompt().min(), 1u);
    EXPECT_EQ(ask.prompt().max(), 1u);

    GameEventStorage ansGes;
    ASSERT_EQ(answer(p, ask.prompt().prompt_id(), {0}, ansGes), Response::RespOk);
    EXPECT_EQ(spell->getCastModes(), QStringList{"DBKill"});

    setPool(p, 3, 0, 0, 0, 0); // W + 2
    GameEventStorage payGes;
    const Paid paid = pay(p, spell, payGes);
    ASSERT_TRUE(paid.response.paid());
    EXPECT_EQ(paid.response.cost(), "2 W");
    EXPECT_EQ(pool(p, "w"), 0);

    arrowToCard(p, spell, token);
    GameEventStorage resGes;
    ASSERT_EQ(resolve(p, spell, resGes), Response::RespOk) << refusalOf(resGes).toStdString();
    EXPECT_EQ(zone(opp, ZoneNames::TABLE)->getCards().size(), 0);
}

TEST_F(SpreeModecostTest, SpreeInteractsWithCostReductionAndAlternativeCost)
{
    startGame();
    Server_Player *p = players[0];
    ASSERT_NE(put(p, "Test Sorcery Reducer", ZoneNames::TABLE), nullptr);

    // 1 G + 1 + 3 = 5 G, reduced by 1 -> 4 G.
    GameEventStorage cast1;
    Server_Card *spree = castFromHand(p, "Test Spree Wild", cast1);
    ASSERT_NE(spree, nullptr);
    GameEventStorage ans1;
    ASSERT_EQ(answer(p, requestOf(cast1).prompt().prompt_id(), {0, 1}, ans1), Response::RespOk);
    setPool(p, 4, 0, 0, 0, 1);
    GameEventStorage pay1Ges;
    const Paid pay1 = pay(p, spree, pay1Ges);
    ASSERT_TRUE(pay1.response.paid());
    EXPECT_EQ(pay1.response.base_cost(), "5 G");
    EXPECT_EQ(pay1.response.cost(), "4 G");
    EXPECT_EQ(pool(p, "w") + pool(p, "g"), 0);

    // AlternativeCost (0) replaces base 3 R, but ModeCost$ 2 still applies on top!
    GameEventStorage cast2;
    Server_Card *alt = castFromHand(p, "Test Spree Alt", cast2);
    ASSERT_NE(alt, nullptr);
    GameEventStorage ans2;
    ASSERT_EQ(answer(p, requestOf(cast2).prompt().prompt_id(), {0}, ans2), Response::RespOk);
    setPool(p, 1, 0, 0, 0, 0); // 1 after reducer on 0 + 2 = 1!
    GameEventStorage pay2Ges;
    const Paid pay2 = pay(p, alt, pay2Ges, Pay{.altCost = true});
    ASSERT_TRUE(pay2.hasResponse);
    EXPECT_TRUE(pay2.response.paid()) << pay2.response.DebugString();
    EXPECT_TRUE(pay2.response.alt_cost_paid());
    EXPECT_EQ(pay2.response.base_cost(), "2");
    EXPECT_EQ(pay2.response.cost(), "1");
    EXPECT_EQ(pool(p, "w"), 0);
}

TEST_F(SpreeModecostTest, RepeatableModeAddsModeCostEachTimePicked)
{
    startGame();
    Server_Player *p = players[0];
    Server_Player *opp = players[1];

    GameEventStorage castGes;
    Server_Card *spell = castFromHand(p, "Test Spree Repeat", castGes);
    ASSERT_NE(spell, nullptr);
    const Event_PromptRequest ask = requestOf(castGes);
    ASSERT_TRUE(game->getPendingResolve() != nullptr);
    EXPECT_TRUE(game->getPendingResolve()->spec.repeatable);

    GameEventStorage ansGes;
    ASSERT_EQ(answer(p, ask.prompt().prompt_id(), {0, 0}, ansGes), Response::RespOk);
    EXPECT_EQ(spell->getCastModes(), (QStringList{"DBPing", "DBPing"}));

    setPool(p, 2, 0, 0, 1, 0); // R + 1 + 1 = 2 R
    GameEventStorage payGes;
    const Paid paid = pay(p, spell, payGes);
    ASSERT_TRUE(paid.response.paid());
    EXPECT_EQ(paid.response.cost(), "2 R");
    EXPECT_EQ(pool(p, "w") + pool(p, "r"), 0);

    GameEventStorage resGes;
    ASSERT_EQ(resolve(p, spell, resGes), Response::RespOk) << refusalOf(resGes).toStdString();
    EXPECT_EQ(opp->getLifeTotal(), 36);
}

TEST_F(SpreeModecostTest, UndoManaUndoResolveAndUndoCastRestoreStateCleanly)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *swamp = put(p, "Swamp", ZoneNames::TABLE);
    ASSERT_NE(swamp, nullptr);

    GameEventStorage castGes;
    Server_Card *spell = castFromHand(p, "Test Spree Black", castGes);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ansGes;
    ASSERT_EQ(answer(p, requestOf(castGes).prompt().prompt_id(), {0, 1}, ansGes), Response::RespOk);
    ASSERT_TRUE(spell->getCastModesChosen());
    EXPECT_TRUE(spell->getAnnotation().contains("Chosen mode:"));

    // Pay B + B B + 2 = 2 B B B (2 W, 2 B in pool + tap Swamp for 3rd B).
    setPool(p, 2, 0, 2, 0, 0);
    GameEventStorage payGes;
    const Paid paid = pay(p, spell, payGes, Pay{.sources = {swamp->getId()}});
    ASSERT_TRUE(paid.response.paid());
    EXPECT_EQ(paid.response.cost(), "2 B B B");
    EXPECT_EQ(pool(p, "w"), 0);
    EXPECT_EQ(pool(p, "b"), 0);
    EXPECT_TRUE(swamp->getTapped());
    EXPECT_EQ(spell->getManaSpent(), (QList<int>{2, 0, 3, 0, 0, 0}));

    // Undo mana: untaps Swamp, restores 2 W 2 B to pool, clears manaSpent, preserves castModes on stack.
    GameEventStorage undoManaGes;
    ASSERT_EQ(undoMana(p, undoManaGes), Response::RespOk);
    EXPECT_FALSE(swamp->getTapped());
    EXPECT_EQ(pool(p, "w"), 2);
    EXPECT_EQ(pool(p, "b"), 2);
    EXPECT_TRUE(spell->getManaSpent().isEmpty());
    EXPECT_TRUE(spell->getCastModesChosen());
    EXPECT_EQ(spell->getCastModes(), (QStringList{"DBDraw", "DBLife"}));

    // Re-pay and resolve.
    GameEventStorage repayGes;
    ASSERT_TRUE(pay(p, spell, repayGes, Pay{.sources = {swamp->getId()}}).response.paid());
    arrowToPlayer(p, spell, p);
    const int handBefore = zone(p, ZoneNames::HAND)->getCards().size();
    GameEventStorage resGes;
    ASSERT_EQ(resolve(p, spell, resGes), Response::RespOk) << refusalOf(resGes).toStdString();
    EXPECT_EQ(zone(p, ZoneNames::HAND)->getCards().size(), handBefore + 3);
    EXPECT_EQ(p->getLifeTotal(), 44);
    ASSERT_EQ(zone(p, ZoneNames::GRAVE)->getCards().size(), 1);
    EXPECT_FALSE(zone(p, ZoneNames::GRAVE)->getCards().first()->getCastModesChosen());

    // Undo resolve: returns spell to stack with castModes, annotation, and manaSpent restored.
    GameEventStorage undoResGes;
    ASSERT_EQ(undoResolve(p, undoResGes), Response::RespOk);
    EXPECT_EQ(zone(p, ZoneNames::HAND)->getCards().size(), handBefore);
    EXPECT_EQ(p->getLifeTotal(), 40);
    Server_Card *back = zone(p, ZoneNames::STACK)->getCards().last();
    EXPECT_TRUE(back->getCastModesChosen());
    EXPECT_EQ(back->getCastModes(), (QStringList{"DBDraw", "DBLife"}));
    EXPECT_TRUE(back->getAnnotation().contains("Chosen mode:"));
    EXPECT_EQ(back->getManaSpent(), (QList<int>{2, 0, 3, 0, 0, 0}));

    // Undo cast (move card back to hand): clears castModes and annotation; recasting prompts again.
    CardToMove backMove;
    backMove.set_card_id(back->getId());
    GameEventStorage retGes;
    ASSERT_EQ(p->moveCard(retGes, zone(p, ZoneNames::STACK), {&backMove}, zone(p, ZoneNames::HAND), 0, 0),
              Response::RespOk);
    Server_Card *inHand = nullptr;
    for (Server_Card *c : zone(p, ZoneNames::HAND)->getCards()) {
        if (c->getName() == "Test Spree Black") {
            inHand = c;
        }
    }
    ASSERT_NE(inHand, nullptr);
    EXPECT_FALSE(inHand->getCastModesChosen());
    EXPECT_TRUE(inHand->getCastModes().isEmpty());
    EXPECT_FALSE(inHand->getAnnotation().contains("Chosen mode:"));

    GameEventStorage recastGes;
    ASSERT_NE(castFromHand(p, "Test Spree Black", recastGes), nullptr);
    EXPECT_EQ(requestOf(recastGes).prompt().kind(), ServerInfo_Prompt::PICK_MODE);
}

TEST_F(SpreeModecostTest, CancelledCastPromptAndManualOrUnreadableRefusals)
{
    startGame();
    Server_Player *p = players[0];

    // Cancelled cast prompt falls back to asking at resolve time.
    GameEventStorage castGes;
    Server_Card *spell = castFromHand(p, "Test Tiered Magic", castGes);
    ASSERT_NE(spell, nullptr);
    GameEventStorage cancelGes;
    ASSERT_EQ(cancelPrompt(p, requestOf(castGes).prompt().prompt_id(), cancelGes), Response::RespOk);
    EXPECT_FALSE(spell->getCastModesChosen());

    setPool(p, 5, 2, 0, 0, 0);
    GameEventStorage payUncertain;
    const Paid uncertain = pay(p, spell, payUncertain);
    EXPECT_EQ(uncertain.response.status(), Response_PayCost::UNSUPPORTED);
    EXPECT_TRUE(uncertain.hasReason("cost:modes"));

    GameEventStorage resAskGes;
    ASSERT_EQ(resolve(p, spell, resAskGes), Response::RespOk);
    const Event_PromptRequest resAsk = requestOf(resAskGes);
    ASSERT_EQ(resAsk.prompt().kind(), ServerInfo_Prompt::PICK_MODE);
    const int handBefore = zone(p, ZoneNames::HAND)->getCards().size();
    GameEventStorage resAnsGes;
    ASSERT_EQ(answer(p, resAsk.prompt().prompt_id(), {1}, resAnsGes), Response::RespOk);
    EXPECT_EQ(zone(p, ZoneNames::HAND)->getCards().size(), handBefore + 2);

    // Unreadable ModeCost$ X refuses cast prompt, pay, and resolve (recording gap).
    GameEventStorage badCastGes;
    Server_Card *bad = castFromHand(p, "Test Spree Bad", badCastGes);
    ASSERT_NE(bad, nullptr);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    GameEventStorage badPayGes;
    const Paid badPay = pay(p, bad, badPayGes);
    EXPECT_EQ(badPay.response.status(), Response_PayCost::UNSUPPORTED);
    GameEventStorage badResGes;
    EXPECT_NE(resolve(p, bad, badResGes), Response::RespOk);
    EXPECT_FALSE(refusalOf(badResGes).isEmpty());
}

TEST_F(SpreeModecostTest, ManualModeAsksNothingAndRefusesAutomation)
{
    startGame(false);
    Server_Player *p = players[0];
    GameEventStorage castGes;
    Server_Card *spell = castFromHand(p, "Test Spree Wild", castGes);
    ASSERT_NE(spell, nullptr);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_FALSE(spell->getCastModesChosen());
    EXPECT_EQ(pay(p, spell, castGes).code, Response::RespFunctionNotAllowed);
    EXPECT_EQ(resolve(p, spell, castGes), Response::RespFunctionNotAllowed);
}

} // namespace
