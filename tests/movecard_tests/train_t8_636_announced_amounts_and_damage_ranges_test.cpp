/** @file train_t8_636_announced_amounts_and_damage_ranges_test.cpp
 *  @brief t8-636: `Unattach<Equipment.Attached+cmcEQX/..>` announces X (Captain America), and the support check
 *         reads the announced amounts of Nahiri's Sacrifice. Scripts are made-up cards in Forge syntax.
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
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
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
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

const char *kScripts[][2] = {
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"sword", "Name:Test Sword\nManaCost:3\nTypes:Artifact Equipment\n"},
    {"blade", "Name:Test Blade\nManaCost:1\nTypes:Artifact Equipment\n"},
    // The unattached Equipment's mana value is the X the cost announces, read back as Count$xPaid.
    {"hero", "Name:Test Hero\nManaCost:2\nTypes:Creature Human\nPT:2/2\n"
             "A:AB$ GainLife | Cost$ Unattach<Equipment.Attached+cmcEQX/an Equipment attached to NICKNAME> | "
             "Announce$ X | LifeAmount$ X\nSVar:X:Count$xPaid\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Hero", "Test Sword", "Test Blade"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 30; ++i) {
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

struct Paid
{
    Response::ResponseCode code = Response::RespInternalError;
    Response_PayCost response;
    bool hasResponse = false;

    [[nodiscard]] bool hasIssueContaining(const char *text) const
    {
        for (const std::string &issue : response.issues()) {
            if (QString::fromStdString(issue).contains(QLatin1String(text))) {
                return true;
            }
        }
        return false;
    }
};

struct Pay
{
    bool preview = false;
    int x = -1; ///< the X to pay; negative sends none
    bool hasPayment = false;
    int w = 0, u = 0, b = 0, r = 0, g = 0, c = 0;
    QList<int> sources;          ///< card ids to tap (ability 0)
    QList<QString> sourceChoice; ///< one choice per source, empty for none
};

class T8636Test : public ::testing::Test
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

    void startGame(bool commander = false, bool automate = true)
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
                          .commanderRules = commander,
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

    /// Moves the first card called @p name from hand or library to @p to and returns it.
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

    static void move(Server_Player *player, Server_Card *card, const char *from, const char *to)
    {
        CardToMove cardToMove;
        cardToMove.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(player->moveCard(ges, zone(player, from), {&cardToMove}, zone(player, to), 0, 0), Response::RespOk);
    }

    static Server_Counter *counter(Server_Player *player, const QString &name)
    {
        for (Server_Counter *c : player->getCounters()) {
            if (c->getName() == name) {
                return c;
            }
        }
        return nullptr;
    }

    static int pool(Server_Player *player, const QString &name)
    {
        const Server_Counter *c = counter(player, name);
        return c ? c->getCount() : -1;
    }

    static void setPool(Server_Player *player, const QString &name, int value)
    {
        Server_Counter *c = counter(player, name);
        ASSERT_NE(c, nullptr);
        ASSERT_TRUE(c->setCount(value) || c->getCount() == value);
    }

    static Paid pay(Server_Player *player, const Server_Card *spell, GameEventStorage &ges, const Pay &p = {})
    {
        Command_PayCost cmd;
        cmd.set_card_id(spell ? spell->getId() : 12345);
        cmd.set_preview(p.preview);
        if (p.x >= 0) {
            cmd.set_x(p.x);
        }
        if (p.hasPayment) {
            auto *m = cmd.mutable_payment();
            m->set_w(p.w);
            m->set_u(p.u);
            m->set_b(p.b);
            m->set_r(p.r);
            m->set_g(p.g);
            m->set_c(p.c);
        }
        for (int i = 0; i < p.sources.size(); ++i) {
            auto *source = cmd.add_sources();
            source->set_card_id(p.sources[i]);
            if (!p.sourceChoice.value(i).isEmpty()) {
                source->add_choice(p.sourceChoice[i].toStdString());
            }
        }
        ResponseContainer rc(0);
        Paid result;
        result.code = player->cmdPayCost(cmd, rc, ges);
        if (auto *re = dynamic_cast<Response_PayCost *>(rc.getResponseExtension())) {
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

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    /// Activates ability 0 of @p source with pay_cost and the given X; returns the token on the stack (or null).
    static Server_Card *activate(Server_Player *player, const Server_Card *source, int x, GameEventStorage &ges)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(source->getId());
        cmd.set_ability_index(0);
        cmd.set_pay_cost(true);
        if (x >= 0) { // unused here
            cmd.set_x(x);
        }
        ResponseContainer rc(0);
        EXPECT_EQ(player->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
        const auto notices = noticesOf(ges, Event_GameLogNotice::ABILITY_ACTIVATED);
        return notices.isEmpty() ? nullptr : zone(player, ZoneNames::STACK)->getCard(notices.first().card_id());
    }

    static void attachTo(Server_Card *aura, Server_Card *host)
    {
        Command_AttachCard attach;
        attach.set_start_zone(ZoneNames::TABLE);
        attach.set_card_id(aura->getId());
        attach.set_target_player_id(host->getZone()->getPlayer()->getPlayerId());
        attach.set_target_zone(ZoneNames::TABLE);
        attach.set_target_card_id(host->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(aura->getZone()->getPlayer()->cmdAttachCard(attach, rc, ges), Response::RespOk);
        ASSERT_EQ(aura->getParentCard(), host);
    }

    static int handSize(Server_Player *player)
    {
        return zone(player, ZoneNames::HAND)->getCards().size();
    }
};

const char *kCaptain =
    "Name:Cap\nManaCost:R W U\nTypes:Legendary Creature Human Soldier Hero\nPT:4/4\n"
    "A:AB$ DealDamage | Cost$ 3 Unattach<Equipment.Attached+cmcEQX/an Equipment attached to NICKNAME> | Announce$ X | "
    "XAnnounceTitle$ mana value | ValidTgts$ Any | TgtPrompt$ Select | NumDmg$ X | TargetMin$ 1 | TargetMax$ 3 | "
    "DividedAsYouChoose$ X | SpellDescription$ x\nSVar:X:Count$xPaid\n";
const char *kNahiri =
    "Name:Nahiri\nManaCost:1 R\nTypes:Sorcery\n"
    "A:SP$ DealDamage | Cost$ 1 R Sac<1/Creature.cmcEQX;Artifact.cmcEQX/artifact or creature with mana value X> | "
    "Announce$ X | ValidTgts$ Creature | TgtPrompt$ Select | NumDmg$ X | TargetMin$ 0 | TargetMax$ MaxTgts | "
    "DividedAsYouChoose$ X | SpellDescription$ x\nSVar:MaxTgts:Count$Valid Creature\nSVar:X:Count$xPaid\n";

bool supported(const char *text)
{
    const rules::FaceSupport s = rules::checkSupport(rules::CardScript::parse(QString::fromLatin1(text)).faces[0]);
    if (s.abilities.isEmpty()) {
        return false;
    }
    for (const auto &a : s.abilities) {
        if (!a.supported) {
            return false;
        }
    }
    return true;
}

TEST_F(T8636Test, CaptainAmericaShapeIsSupported)
{
    EXPECT_TRUE(supported(kCaptain));
}

TEST_F(T8636Test, NahirisSacrificeShapeIsSupported)
{
    EXPECT_TRUE(supported(kNahiri));
}

TEST_F(T8636Test, UnattachedEquipmentsManaValueIsTheAnnouncedX)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *hero = put(p, "Test Hero");
    Server_Card *sword = put(p, "Test Sword");
    Server_Card *blade = put(p, "Test Blade");
    ASSERT_TRUE(hero && sword && blade);
    attachTo(sword, hero);
    attachTo(blade, hero);
    GameEventStorage ges;
    Server_Card *token = activate(p, hero, -1, ges);
    ASSERT_NE(token, nullptr);
    GameEventStorage payEvents;
    ASSERT_EQ(pay(p, token, payEvents).code, Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    GameEventStorage answerEvents;
    ASSERT_EQ(
        p->answerAltCostPay(*game->getPendingResolve(), {QStringLiteral("c%1").arg(sword->getId())}, answerEvents),
        Response::RespOk);
    EXPECT_EQ(token->getXPaid(), 3) << "the unattached Equipment's mana value";
    EXPECT_EQ(sword->getParentCard(), nullptr) << "the picked Equipment came off";
    EXPECT_EQ(blade->getParentCard(), hero) << "the other one stays";
    const int life = p->getLifeTotal();
    GameEventStorage resolveEvents;
    ASSERT_EQ(resolve(p, token, resolveEvents), Response::RespOk);
    EXPECT_EQ(p->getLifeTotal(), life + 3) << "the effect reads the same X";
}

TEST_F(T8636Test, UndoPutsTheEquipmentBack)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *hero = put(p, "Test Hero");
    Server_Card *sword = put(p, "Test Sword");
    ASSERT_TRUE(hero && sword);
    attachTo(sword, hero);
    GameEventStorage ges;
    Server_Card *token = activate(p, hero, -1, ges);
    ASSERT_NE(token, nullptr);
    GameEventStorage payEvents;
    ASSERT_EQ(pay(p, token, payEvents).code, Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    GameEventStorage answerEvents;
    ASSERT_EQ(
        p->answerAltCostPay(*game->getPendingResolve(), {QStringLiteral("c%1").arg(sword->getId())}, answerEvents),
        Response::RespOk);
    ASSERT_EQ(sword->getParentCard(), nullptr);
    GameEventStorage undo;
    EXPECT_EQ(undoMana(p, undo), Response::RespOk);
    EXPECT_EQ(sword->getParentCard(), hero) << "the Equipment is attached again";
}

} // namespace
