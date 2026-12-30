/** @file t8_567_splice_offer_the_splice_and_charge_it_test.cpp
 *  @brief SPLICE (CR 702.47): casting a spell offers the cards in hand whose Splice line matches it, the
 *         chosen cards are revealed and stay in hand, their costs are added to the payment, and their effects
 *         resolve as part of the spell. Only the caster learns of the offer and of the cards not chosen. Uses
 *         made-up scripts only.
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
#include <functional>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_closed.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/event_reveal_cards.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/alt_cast_spec.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>
#include <memory>
#include <vector>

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
    {"ox", "Name:Test Ox\nManaCost:2 G\nTypes:Creature Ox\nPT:2/4\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"island", "Name:Island\nTypes:Basic Land Island\n"},
    {"mountain", "Name:Mountain\nTypes:Basic Land Mountain\n"},
    // An Arcane spell with no target: the host of the splice.
    {"arcane_host", "Name:Test Arcane Host\nManaCost:1 U\nTypes:Instant Arcane\n"
                    "A:SP$ Draw | NumCards$ 1 | SpellDescription$ Draw a card.\n"},
    // Glacial Ray shape: splice onto Arcane for {1}{R}, deals 2 damage to any target.
    {"splice_ray", "Name:Test Splice Ray\nManaCost:1 R\nTypes:Instant Arcane\nK:Splice:Arcane:1 R\n"
                   "A:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 2 | SpellDescription$ CARDNAME deals 2 damage to "
                   "any target.\n"},
    // Splice onto instant or sorcery: matches a plain Instant.
    {"splice_spark", "Name:Test Splice Spark\nManaCost:R\nTypes:Instant\nK:Splice:Instant,Sorcery:R\n"
                     "A:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 1 | SpellDescription$ CARDNAME deals 1 damage to "
                     "any target.\n"},
    // A host that is not Arcane: the Arcane splice is not offered for it.
    {"plain_host", "Name:Test Plain Host\nManaCost:U\nTypes:Instant\n"
                   "A:SP$ Draw | NumCards$ 1 | SpellDescription$ Draw a card.\n"},
    // A sorcery host for the Instant,Sorcery splice.
    {"sorcery_host", "Name:Test Sorcery Host\nManaCost:1 B\nTypes:Sorcery\n"
                     "A:SP$ Draw | NumCards$ 1 | SpellDescription$ Draw a card.\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Arcane Host", "Test Splice Ray", "Test Splice Spark", "Test Plain Host",
                             "Test Sorcery Host", "Test Bear", "Test Ox"}) {
        for (int i = 0; i < 6; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Island", "main");
        deck.addCard("Forest", "main");
        deck.addCard("Mountain", "main");
    }
    return deck.writeToString_Native().toStdString();
}

struct Paid
{
    Response::ResponseCode code = Response::RespInternalError;
    Response_PayCost response;
    bool hasResponse = false;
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

bool hasPrompt(const GameEventStorage &ges)
{
    for (const auto *item : ges.getGameEventList()) {
        if (item->getGameEvent().HasExtension(Event_PromptRequest::ext)) {
            return true;
        }
    }
    return false;
}

/// The reveal events of @p ges mention @p cardId.
bool revealsCard(const GameEventStorage &ges, int cardId)
{
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (!event.HasExtension(Event_RevealCards::ext)) {
            continue;
        }
        for (const int id : event.GetExtension(Event_RevealCards::ext).card_id()) {
            if (id == cardId) {
                return true;
            }
        }
    }
    return false;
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

class SpliceTest : public ::testing::Test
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

    static Server_Card *inHand(Server_Player *player, const QString &name)
    {
        for (Server_Card *card : zone(player, ZoneNames::HAND)->getCards()) {
            if (card->getName() == name) {
                return card;
            }
        }
        return nullptr;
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
        Server_Card *card = inHand(player, name);
        if (!card) {
            card = put(player, name, ZoneNames::HAND);
        }
        EXPECT_NE(card, nullptr);
        if (!card) {
            return nullptr;
        }
        Server_CardZone *stack = zone(player, ZoneNames::STACK);
        const QList<Server_Card *> before = stack->getCards();
        CardToMove move;
        move.set_card_id(card->getId());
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

    static Paid pay(Server_Player *player, const Server_Card *spell, GameEventStorage &ges)
    {
        Command_PayCost cmd;
        cmd.set_card_id(spell ? spell->getId() : 12345);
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

    static void setPool(Server_Player *player, int w, int u, int b, int r, int g)
    {
        const QMap<QString, int> values{{"w", w}, {"u", u}, {"b", b}, {"r", r}, {"g", g}, {"x", 0}};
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

TEST_F(SpliceTest, CastingOffersMatchingCardsInHandAndRevealsTheChosenOnes)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *ray = put(p, "Test Splice Ray", ZoneNames::HAND);
    ASSERT_NE(ray, nullptr);

    GameEventStorage castGes;
    Server_Card *spell = castFromHand(p, "Test Arcane Host", castGes);
    ASSERT_NE(spell, nullptr);
    const Event_PromptRequest ask = requestOf(castGes);
    ASSERT_EQ(ask.prompt().kind(), ServerInfo_Prompt::PICK_CARDS);
    EXPECT_EQ(ask.prompt().min(), 0u); // none is a valid answer
    ASSERT_EQ(ask.prompt().options_size(), 1);
    EXPECT_EQ(ask.prompt().options(0).card_id(), ray->getId());
    EXPECT_EQ(QString::fromStdString(ask.prompt().options(0).label()), QStringLiteral("Test Splice Ray (1 R)"));
    EXPECT_FALSE(revealsCard(castGes, ray->getId())); // only a card that is spliced is revealed

    GameEventStorage ansGes;
    ASSERT_EQ(answer(p, ask.prompt().prompt_id(), {0}, ansGes), Response::RespOk);
    EXPECT_EQ(spell->getSplicedCardIds(), QList<int>{ray->getId()});
    EXPECT_TRUE(revealsCard(ansGes, ray->getId()));
    EXPECT_TRUE(spell->getAnnotation().contains(QStringLiteral("Spliced: Test Splice Ray")));
    // It stays in hand: splicing reveals the card, it does not move it.
    EXPECT_EQ(ray->getZone()->getName(), QLatin1String(ZoneNames::HAND));
}

TEST_F(SpliceTest, TheSpliceCostIsChargedWithTheSpell)
{
    startGame();
    Server_Player *p = players[0];
    ASSERT_NE(put(p, "Test Splice Ray", ZoneNames::HAND), nullptr);

    GameEventStorage castGes;
    Server_Card *spell = castFromHand(p, "Test Arcane Host", castGes);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ansGes;
    ASSERT_EQ(answer(p, requestOf(castGes).prompt().prompt_id(), {0}, ansGes), Response::RespOk);

    setPool(p, 0, 2, 0, 2, 0); // {1}{U} for the host, {1}{R} for the ray
    GameEventStorage payGes;
    const Paid paid = pay(p, spell, payGes);
    ASSERT_TRUE(paid.hasResponse);
    EXPECT_TRUE(paid.response.paid()) << paid.response.DebugString();
    EXPECT_EQ(paid.response.cost(), "1 U 1 R");
    EXPECT_EQ(pool(p, "u") + pool(p, "r"), 0);

    // The whole payment (the splice's cost included) is one undo unit; the spliced card is still recorded on the
    // spell and still in hand.
    GameEventStorage undoGes;
    ASSERT_EQ(undoMana(p, undoGes), Response::RespOk);
    EXPECT_EQ(pool(p, "u") + pool(p, "r"), 4);
    EXPECT_FALSE(spell->getSplicedCardIds().isEmpty());
}

TEST_F(SpliceTest, DecliningTheOfferChargesOnlyTheSpell)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *ray = put(p, "Test Splice Ray", ZoneNames::HAND);
    ASSERT_NE(ray, nullptr);

    GameEventStorage castGes;
    Server_Card *spell = castFromHand(p, "Test Arcane Host", castGes);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ansGes;
    ASSERT_EQ(answer(p, requestOf(castGes).prompt().prompt_id(), {}, ansGes), Response::RespOk);
    EXPECT_TRUE(spell->getSplicedCardIds().isEmpty());
    EXPECT_EQ(ray->getZone()->getName(), QLatin1String(ZoneNames::HAND));

    setPool(p, 0, 1, 0, 1, 0); // two mana: enough for {1}{U}, not for the ray's {1}{R} as well
    GameEventStorage payGes;
    const Paid paid = pay(p, spell, payGes);
    ASSERT_TRUE(paid.hasResponse);
    EXPECT_TRUE(paid.response.paid()) << paid.response.DebugString();
    EXPECT_EQ(paid.response.cost(), "1 U"); // the ray's cost was not charged
}

TEST_F(SpliceTest, TheSplicedEffectResolvesWithTheSpell)
{
    startGame();
    Server_Player *p = players[0];
    Server_Player *opp = players[1];
    ASSERT_NE(put(p, "Test Splice Ray", ZoneNames::HAND), nullptr);
    Server_Card *ox = put(opp, "Test Ox");
    ASSERT_NE(ox, nullptr);

    GameEventStorage castGes;
    Server_Card *spell = castFromHand(p, "Test Arcane Host", castGes);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ansGes;
    ASSERT_EQ(answer(p, requestOf(castGes).prompt().prompt_id(), {0}, ansGes), Response::RespOk);

    setPool(p, 0, 2, 0, 2, 0);
    GameEventStorage payGes;
    ASSERT_TRUE(pay(p, spell, payGes).response.paid());
    arrowToCard(p, spell, ox); // the ray's target

    GameEventStorage resGes;
    ASSERT_EQ(resolve(p, spell, resGes), Response::RespOk) << refusalOf(resGes).toStdString();
    EXPECT_EQ(ox->getDamage(), 2);
}

TEST_F(SpliceTest, TheArcaneSpliceIsNotOfferedForANonArcaneSpell)
{
    startGame();
    Server_Player *p = players[0];
    ASSERT_NE(put(p, "Test Splice Ray", ZoneNames::HAND), nullptr);

    GameEventStorage castGes;
    Server_Card *spell = castFromHand(p, "Test Plain Host", castGes);
    ASSERT_NE(spell, nullptr);
    EXPECT_FALSE(hasPrompt(castGes));
    EXPECT_TRUE(spell->getSplicedCardIds().isEmpty());
}

TEST(SpliceSpecSupport, SpliceLinesReadTheirTypesAndCost)
{
    // Arcane matches an Arcane spell only; "Instant,Sorcery" matches either.
    const rules::AltCastSpec arcane = rules::AltCastSpec::parse(QStringLiteral("Splice:Arcane:1 R"));
    ASSERT_EQ(arcane.kind, rules::AltCastSpec::Splice);
    EXPECT_TRUE(arcane.isSupported());
    EXPECT_TRUE(arcane.spliceMatches(QStringList{"Instant", "Arcane"}));
    EXPECT_FALSE(arcane.spliceMatches(QStringList{"Instant"}));

    const rules::AltCastSpec either = rules::AltCastSpec::parse(QStringLiteral("Splice:Instant,Sorcery:2 U"));
    ASSERT_EQ(either.kind, rules::AltCastSpec::Splice);
    EXPECT_TRUE(either.isSupported());
    EXPECT_TRUE(either.spliceMatches(QStringList{"Sorcery"}));
    EXPECT_TRUE(either.spliceMatches(QStringList{"Instant"}));
    EXPECT_FALSE(either.spliceMatches(QStringList{"Enchantment"}));

    // A non-mana splice cost stays manual for now.
    const rules::AltCastSpec discard = rules::AltCastSpec::parse(QStringLiteral("Splice:Arcane:Discard<1/Card>"));
    EXPECT_EQ(discard.kind, rules::AltCastSpec::Splice);
    EXPECT_FALSE(discard.isSupported());
}

// ---- what each client is sent -------------------------------------------------------------------------------------

class RecordingUi : public QuietUserInterface
{
public:
    using QuietUserInterface::QuietUserInterface;
    using QuietUserInterface::sendProtocolItem;
    std::vector<GameEventContainer> received;
    void sendProtocolItem(const GameEventContainer &cont) override
    {
        received.push_back(cont);
    }

    /// Everything received, as text.
    std::string text() const
    {
        std::string all;
        for (const GameEventContainer &cont : received) {
            all += cont.DebugString() + "----\n";
        }
        return all;
    }
    bool mentions(const std::string &what) const
    {
        return text().find(what) != std::string::npos;
    }
    /// The last question received that was not closed since (prompt id 0: none).
    ServerInfo_Prompt openPrompt() const
    {
        ServerInfo_Prompt open;
        for (const GameEventContainer &cont : received) {
            for (const GameEvent &event : cont.event_list()) {
                if (event.HasExtension(Event_PromptRequest::ext)) {
                    open = event.GetExtension(Event_PromptRequest::ext).prompt();
                } else if (event.HasExtension(Event_PromptClosed::ext) &&
                           event.GetExtension(Event_PromptClosed::ext).prompt_id() == open.prompt_id()) {
                    open.Clear();
                }
            }
        }
        return open;
    }
};

/// Two players and a spectator, driven through whole commands so each client's messages can be read.
struct Table
{
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[4];
    std::unique_ptr<RecordingUi> uis[4]; ///< caster, opponent, spectator, a spectator who joins later
    Server_Game *game = nullptr;
    Server_Player *caster = nullptr;
    Server_Player *opponent = nullptr;

    /// @p withSplice false: the same cards without their Splice lines, so nothing is ever offered.
    explicit Table(bool withSplice, bool spectatorsSeeEverything = false)
    {
        const QString arcane = withSplice ? QStringLiteral("K:Splice:Arcane:R\n") : QString();
        const QList<QPair<QString, QString>> scripts = {
            {"host", "Name:Test Quiet Host\nManaCost:U\nTypes:Instant Arcane\nA:SP$ GainLife | LifeAmount$ 1\n"},
            {"ray",
             "Name:Test Quiet Ray\nManaCost:R\nTypes:Instant Arcane\n" + arcane + "A:SP$ GainLife | LifeAmount$ 2\n"},
            {"echo",
             "Name:Test Quiet Echo\nManaCost:R\nTypes:Instant Arcane\n" + arcane + "A:SP$ GainLife | LifeAmount$ 3\n"},
            {"reply", "Name:Test Quiet Reply\nManaCost:G\nTypes:Instant\nA:SP$ GainLife | LifeAmount$ 4\n"},
            {"asks", "Name:Test Quiet Asks\nManaCost:G\nTypes:Instant\n"
                     "A:SP$ Draw | NumCards$ 1 | SubAbility$ First\n"
                     "SVar:First:DB$ ChoosePlayer | Defined$ You | Choices$ Player | SubAbility$ Second\n"
                     "SVar:Second:DB$ ChoosePlayer | Defined$ You | Choices$ Player\n"},
            {"meadow", "Name:Test Quiet Meadow\nTypes:Land\n"},
        };
        for (const auto &script : scripts) {
            server.library.addScript(script.first, script.second);
        }
        for (int i = 0; i < 4; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = std::make_unique<RecordingUi>(&server, users[i]);
        }
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .maxPlayers = 2,
                          .spectatorsAllowed = true,
                          .spectatorsSeeEverything = spectatorsSeeEverything,
                          .startingLifeTotal = 40,
                          .shareDecklistsOnLoad = false,
                          .automateCardEffects = true};
        game = new Server_Game(config, &room);
        ResponseContainer rc(0);
        game->addPlayer(uis[0].get(), rc, GameRoleInfo{}, false);
        game->addPlayer(uis[1].get(), rc, GameRoleInfo{}, false);
        game->addPlayer(uis[2].get(), rc, GameRoleInfo{.isSpectator = true}, false);
        DeckList deck;
        for (const char *name : {"Test Quiet Host", "Test Quiet Reply", "Test Quiet Asks"}) {
            for (int i = 0; i < 4; ++i) {
                deck.addCard(name, "main");
            }
        }
        deck.addCard("Test Quiet Ray", "main");
        deck.addCard("Test Quiet Echo", "main");
        for (int i = 0; i < 50; ++i) {
            deck.addCard("Test Quiet Meadow", "main");
        }
        for (Server_AbstractPlayer *each : game->getPlayers()) {
            auto *player = qobject_cast<Server_Player *>(each);
            (caster ? opponent : caster) = player;
            Command_DeckSelect cmd;
            cmd.set_deck(deck.writeToString_Native().toStdString());
            GameEventStorage ges;
            player->cmdDeckSelect(cmd, rc, ges);
            player->setReadyStart(true);
        }
        QMetaObject::invokeMethod(game, "doStartGameIfReady", Qt::DirectConnection, Q_ARG(bool, false));
        keepAllOpeningHands(game);
        game->setActivePhase(3);
        for (const char *name : {"Test Quiet Host", "Test Quiet Ray", "Test Quiet Echo"}) {
            toHand(caster, name);
        }
        toHand(opponent, "Test Quiet Reply");
        toHand(opponent, "Test Quiet Asks");
        for (auto &ui : uis) {
            ui->received.clear();
        }
    }

    ~Table()
    {
        delete game;
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    static Server_Card *find(Server_Player *player, const char *zoneName, const QString &name)
    {
        for (Server_Card *card : zone(player, zoneName)->getCards()) {
            if (card->getName() == name) {
                return card;
            }
        }
        return nullptr;
    }

    /// Makes sure @p player holds a card called @p name.
    static void toHand(Server_Player *player, const QString &name)
    {
        if (find(player, ZoneNames::HAND, name)) {
            return;
        }
        const QList<Server_Card *> cards = zone(player, ZoneNames::DECK)->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i);
                GameEventStorage ges;
                player->moveCard(ges, zone(player, ZoneNames::DECK), {&move}, zone(player, ZoneNames::HAND), 0, 0);
                return;
            }
        }
    }

    Response::ResponseCode run(Server_Player *player, const GameCommand &command)
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode code = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return code;
    }

    Response::ResponseCode cast(Server_Player *player, const QString &name)
    {
        Server_Card *card = find(player, ZoneNames::HAND, name);
        if (!card) {
            return Response::RespNameNotFound;
        }
        GameCommand command;
        auto *move = command.MutableExtension(Command_MoveCard::ext);
        move->set_start_player_id(player->getPlayerId());
        move->set_start_zone(ZoneNames::HAND);
        move->set_target_player_id(player->getPlayerId());
        move->set_target_zone(ZoneNames::STACK);
        move->set_x(0);
        move->set_y(0);
        move->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        return run(player, command);
    }

    Response::ResponseCode resolve(Server_Player *player, const QString &name)
    {
        const Server_Card *card = find(player, ZoneNames::STACK, name);
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card ? card->getId() : 12345);
        return run(player, command);
    }

    Response::ResponseCode pay(Server_Player *player, const QString &name)
    {
        const Server_Card *card = find(player, ZoneNames::STACK, name);
        GameCommand command;
        command.MutableExtension(Command_PayCost::ext)->set_card_id(card ? card->getId() : 12345);
        return run(player, command);
    }

    Response::ResponseCode undo(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        return run(player, command);
    }

    Response::ResponseCode
    respond(Server_Player *player, quint32 promptId, const QList<unsigned> &options, bool cancel = false)
    {
        GameCommand command;
        auto *answer = command.MutableExtension(Command_PromptResponse::ext);
        answer->set_prompt_id(promptId);
        for (const unsigned option : options) {
            answer->add_option(option);
        }
        if (cancel) {
            answer->set_cancel(true);
        }
        return run(player, command);
    }

    void joinLateSpectator()
    {
        ResponseContainer rc(0);
        game->addPlayer(uis[3].get(), rc, GameRoleInfo{.isSpectator = true}, false);
        for (const auto &item : rc.getPostResponseQueue()) {
            if (const auto *cont = dynamic_cast<const GameEventContainer *>(item.second)) {
                uis[3]->received.push_back(*cont);
            }
        }
    }

    void tick(int seconds)
    {
        for (int i = 0; i < seconds; ++i) {
            QMetaObject::invokeMethod(game, "pingClockTimeout", Qt::DirectConnection);
        }
    }

    static int optionOf(const ServerInfo_Prompt &prompt, const std::string &name)
    {
        for (int i = 0; i < prompt.options_size(); ++i) {
            if (prompt.options(i).card().name() == name) {
                return i;
            }
        }
        return -1;
    }
};

class SpliceSecrecyTest : public ::testing::Test
{
protected:
    QuietRng testRng;
    void SetUp() override
    {
        rng = &testRng;
    }
    void TearDown() override
    {
        rng = nullptr;
    }

    /// Plays one game where the caster holds cards to splice and the same game where those cards have no Splice line.
    /// @p turnDown ends the offer without splicing. The opponent and the spectators must be sent the very same bytes.
    static void expectNobodyCanTell(const std::function<void(Table &, quint32)> &turnDown)
    {
        Table offered(true);
        Table plain(false);
        for (Table *table : {&offered, &plain}) {
            const bool hasOffer = table == &offered;
            ASSERT_EQ(table->cast(table->caster, "Test Quiet Host"), Response::RespOk);
            const ServerInfo_Prompt prompt = table->uis[0]->openPrompt();
            ASSERT_EQ(prompt.options_size(), hasOffer ? 2 : 0);
            table->joinLateSpectator(); // is sent the whole game state while the offer is open
            if (hasOffer) {
                // The caster's own early tries are refused to the caster alone.
                EXPECT_EQ(table->resolve(table->caster, "Test Quiet Host"), Response::RespContextError);
                EXPECT_TRUE(table->uis[0]->mentions("answer the splice offer first"));
                EXPECT_EQ(table->pay(table->caster, "Test Quiet Host"), Response::RespContextError);
                // Another player who guesses the prompt's id learns nothing.
                EXPECT_EQ(table->respond(table->opponent, prompt.prompt_id(), {0}), Response::RespContextError);
                EXPECT_EQ(table->respond(table->opponent, prompt.prompt_id(), {}, true), Response::RespContextError);
            }
            // The opponent can act as if there were no question.
            EXPECT_EQ(table->cast(table->opponent, "Test Quiet Reply"), Response::RespOk);
            EXPECT_EQ(table->resolve(table->opponent, "Test Quiet Reply"), Response::RespOk);
            // ... and answer questions of their own, which take the offer's place on the caster's screen for a while.
            EXPECT_EQ(table->cast(table->opponent, "Test Quiet Asks"), Response::RespOk);
            EXPECT_EQ(table->resolve(table->opponent, "Test Quiet Asks"), Response::RespOk);
            for (int question = 0; question < 2; ++question) {
                const ServerInfo_Prompt theirs = table->uis[1]->openPrompt();
                ASSERT_GT(theirs.options_size(), 0) << "question " << question;
                EXPECT_EQ(table->respond(table->opponent, theirs.prompt_id(), {0}), Response::RespOk);
            }
            if (hasOffer) {
                EXPECT_EQ(table->uis[0]->openPrompt().prompt_id(), prompt.prompt_id()); // asked again
            }
            if (hasOffer) {
                turnDown(*table, prompt.prompt_id());
                EXPECT_EQ(table->uis[0]->openPrompt().prompt_id(), 0u);
            }
            EXPECT_EQ(table->resolve(table->caster, "Test Quiet Host"), Response::RespOk);
            EXPECT_EQ(table->undo(table->caster), Response::RespOk); // the history is the same too
        }
        for (int i = 1; i < 4; ++i) {
            EXPECT_FALSE(offered.uis[i]->received.empty());
            EXPECT_EQ(offered.uis[i]->text(), plain.uis[i]->text()) << "client " << i;
            EXPECT_FALSE(offered.uis[i]->mentions("Test Quiet Ray"));
            EXPECT_FALSE(offered.uis[i]->mentions("Test Quiet Echo"));
        }
    }
};

TEST_F(SpliceSecrecyTest, NobodyElseCanTellAnOfferWasDeclined)
{
    expectNobodyCanTell(
        [](Table &table, quint32 promptId) { EXPECT_EQ(table.respond(table.caster, promptId, {}), Response::RespOk); });
}

TEST_F(SpliceSecrecyTest, NobodyElseCanTellAnOfferWasCancelled)
{
    expectNobodyCanTell([](Table &table, quint32 promptId) {
        EXPECT_EQ(table.respond(table.caster, promptId, {}, true), Response::RespOk);
    });
}

TEST_F(SpliceSecrecyTest, NobodyElseCanTellAnOfferTimedOut)
{
    // The other game ticks as long, so both send the same pings.
    Table offered(true);
    Table plain(false);
    for (Table *table : {&offered, &plain}) {
        ASSERT_EQ(table->cast(table->caster, "Test Quiet Host"), Response::RespOk);
        ASSERT_EQ(table->uis[0]->openPrompt().options_size(), table == &offered ? 2 : 0);
        table->tick(table->server.getPromptTimeoutSeconds() + 1);
        EXPECT_EQ(table->uis[0]->openPrompt().prompt_id(), 0u);
        EXPECT_EQ(table->resolve(table->caster, "Test Quiet Host"), Response::RespOk);
    }
    EXPECT_TRUE(offered.uis[0]->mentions("nobody answered in time"));
    EXPECT_EQ(offered.uis[1]->text(), plain.uis[1]->text());
    EXPECT_EQ(offered.uis[2]->text(), plain.uis[2]->text());
}

TEST_F(SpliceSecrecyTest, OnlyTheChosenCardIsRevealed)
{
    Table table(true);
    ASSERT_EQ(table.cast(table.caster, "Test Quiet Host"), Response::RespOk);
    const ServerInfo_Prompt prompt = table.uis[0]->openPrompt();
    const int ray = Table::optionOf(prompt, "Test Quiet Ray");
    ASSERT_GE(ray, 0);
    ASSERT_GE(Table::optionOf(prompt, "Test Quiet Echo"), 0);
    ASSERT_EQ(table.respond(table.caster, prompt.prompt_id(), {unsigned(ray)}), Response::RespOk);

    for (int i = 1; i < 3; ++i) {
        int revealed = 0;
        for (const GameEventContainer &cont : table.uis[i]->received) {
            for (const GameEvent &event : cont.event_list()) {
                EXPECT_FALSE(event.HasExtension(Event_PromptRequest::ext));
                EXPECT_FALSE(event.HasExtension(Event_PromptClosed::ext));
                if (event.HasExtension(Event_RevealCards::ext)) {
                    const auto &reveal = event.GetExtension(Event_RevealCards::ext);
                    ASSERT_EQ(reveal.cards_size(), 1);
                    EXPECT_EQ(reveal.cards(0).name(), "Test Quiet Ray");
                    ++revealed;
                }
            }
        }
        EXPECT_EQ(revealed, 1);
        EXPECT_TRUE(table.uis[i]->mentions("Spliced: Test Quiet Ray"));
        EXPECT_FALSE(table.uis[i]->mentions("Test Quiet Echo"));
    }
}

TEST_F(SpliceSecrecyTest, ASpectatorWhoSeesEverythingSeesTheOffer)
{
    Table table(true, true);
    ASSERT_EQ(table.cast(table.caster, "Test Quiet Host"), Response::RespOk);
    EXPECT_EQ(table.uis[2]->openPrompt().options_size(), 2);
    EXPECT_EQ(table.uis[1]->openPrompt().prompt_id(), 0u);
}

TEST_F(SpliceSecrecyTest, UndoingTheCastEndsTheOffer)
{
    Table table(true);
    ASSERT_EQ(table.cast(table.caster, "Test Quiet Host"), Response::RespOk);
    ASSERT_NE(table.uis[0]->openPrompt().prompt_id(), 0u);
    ASSERT_EQ(table.undo(table.caster), Response::RespOk);
    EXPECT_NE(Table::find(table.caster, ZoneNames::HAND, "Test Quiet Host"), nullptr);
    EXPECT_EQ(table.uis[0]->openPrompt().prompt_id(), 0u);
}

TEST_F(SpliceSecrecyTest, UndoingTheAnswerAsksAgain)
{
    Table table(true);
    ASSERT_EQ(table.cast(table.caster, "Test Quiet Host"), Response::RespOk);
    const quint32 promptId = table.uis[0]->openPrompt().prompt_id();
    ASSERT_EQ(table.respond(table.caster, promptId, {0}), Response::RespOk);
    ASSERT_EQ(table.uis[0]->openPrompt().prompt_id(), 0u);
    ASSERT_EQ(table.undo(table.caster), Response::RespOk);
    EXPECT_FALSE(Table::find(table.caster, ZoneNames::STACK, "Test Quiet Host")->getSpliceChosen());
    EXPECT_EQ(table.uis[0]->openPrompt().prompt_id(), promptId);
}

TEST_F(SpliceSecrecyTest, AnOfferRestoredByUndoHasItsFullTime)
{
    Table table(true);
    ASSERT_EQ(table.cast(table.caster, "Test Quiet Host"), Response::RespOk);
    const quint32 promptId = table.uis[0]->openPrompt().prompt_id();
    ASSERT_EQ(table.respond(table.caster, promptId, {0}), Response::RespOk);
    table.tick(table.server.getPromptTimeoutSeconds() + 1);
    ASSERT_EQ(table.undo(table.caster), Response::RespOk);
    table.tick(1);
    EXPECT_EQ(table.uis[0]->openPrompt().prompt_id(), promptId);
}

TEST_F(SpliceSecrecyTest, AnUndoOfALaterCastPutsNoOldDeadlineBack)
{
    Table table(true);
    ASSERT_EQ(table.cast(table.caster, "Test Quiet Host"), Response::RespOk);
    const ServerInfo_Prompt prompt = table.uis[0]->openPrompt();
    const quint32 promptId = prompt.prompt_id();
    const int ray = Table::optionOf(prompt, "Test Quiet Ray");
    ASSERT_GE(ray, 0);
    table.tick(60);
    ASSERT_EQ(table.cast(table.caster, "Test Quiet Echo"), Response::RespOk);
    ASSERT_EQ(table.respond(table.caster, promptId, {unsigned(ray)}), Response::RespOk);
    ASSERT_EQ(table.undo(table.caster), Response::RespOk); // the answer
    table.tick(table.server.getPromptTimeoutSeconds() - 1);
    ASSERT_EQ(table.undo(table.caster), Response::RespOk); // the later cast
    table.tick(1);
    EXPECT_EQ(table.uis[0]->openPrompt().prompt_id(), promptId);
}

TEST_F(SpliceSecrecyTest, ConcedingEndsTheOfferWithoutAWord)
{
    Table offered(true);
    Table plain(false);
    for (Table *table : {&offered, &plain}) {
        ASSERT_EQ(table->cast(table->caster, "Test Quiet Host"), Response::RespOk);
        GameCommand command;
        command.MutableExtension(Command_Concede::ext);
        EXPECT_EQ(table->run(table->caster, command), Response::RespOk);
        EXPECT_EQ(table->uis[0]->openPrompt().prompt_id(), 0u);
    }
    EXPECT_EQ(offered.uis[1]->text(), plain.uis[1]->text());
    EXPECT_EQ(offered.uis[2]->text(), plain.uis[2]->text());
}

TEST_F(SpliceSecrecyTest, ACancelledOfferIsNotAskedAgain)
{
    Table table(true);
    ASSERT_EQ(table.cast(table.caster, "Test Quiet Host"), Response::RespOk);
    const quint32 promptId = table.uis[0]->openPrompt().prompt_id();
    ASSERT_EQ(table.cast(table.caster, "Test Quiet Echo"), Response::RespOk);
    ASSERT_EQ(table.respond(table.caster, promptId, {}, true), Response::RespOk);
    ASSERT_EQ(table.undo(table.caster), Response::RespOk); // takes back the second cast
    EXPECT_EQ(table.uis[0]->openPrompt().prompt_id(), 0u);
}

TEST_F(SpliceSecrecyTest, AnOfferHiddenByANewerOneIsAskedAgain)
{
    Table table(true);
    ASSERT_EQ(table.cast(table.caster, "Test Quiet Host"), Response::RespOk);
    const quint32 first = table.uis[0]->openPrompt().prompt_id();
    ASSERT_EQ(table.cast(table.caster, "Test Quiet Echo"), Response::RespOk);
    const quint32 second = table.uis[0]->openPrompt().prompt_id();
    ASSERT_NE(first, second);
    ASSERT_EQ(table.respond(table.caster, second, {}), Response::RespOk);
    EXPECT_EQ(table.uis[0]->openPrompt().prompt_id(), first);
}

} // namespace
