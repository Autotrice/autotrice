/** @file t8_079_card_valued_references_attachedto_test.cpp
 *  @brief T8-079: ChangeZone AttachedTo$ <card selector>: the caster picks the host among the permanents it names.
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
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
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/commands.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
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
    {"relic", "Name:Test Relic\nManaCost:1\nTypes:Artifact\n"},
    {"aura", "Name:Test Aura\nManaCost:R\nTypes:Enchantment Aura\nK:Enchant:Creature\n"},
    // A creature that returns a targeted Aura from a graveyard attached to itself (Magnetic Snuffler).
    {"host",
     "Name:Test Host\nManaCost:2\nTypes:Creature Golem\nPT:2/2\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigReturn\n"
     "SVar:TrigReturn:DB$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | ValidTgts$ Aura | "
     "AttachedTo$ Self\n"},
    // Nomad Mythmaker-like: the returned Aura enters attached to a creature the caster picks.
    {"myth",
     "Name:Test Myth\nManaCost:2\nTypes:Creature Golem\nPT:2/2\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigReturn\n"
     "SVar:TrigReturn:DB$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | ValidTgts$ Aura | "
     "AttachedTo$ Creature.YouCtrl\n"},
    {"mythOpp",
     "Name:Test Myth Opp\nManaCost:2\nTypes:Creature Golem\nPT:2/2\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigReturn\n"
     "SVar:TrigReturn:DB$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | ValidTgts$ Aura | "
     "AttachedTo$ Creature.sharesCreatureTypeWith TriggeredCardLKICopy\n"},
    // Reins of the Vinesteed: when a creature dies, return this Aura attached to a creature sharing a type with it.
    {"reins", "Name:Test Reins\nManaCost:2 G\nTypes:Enchantment Aura\nK:Enchant:Creature\n"
              "T:Mode$ ChangesZone | ValidCard$ Card.EnchantedBy | Origin$ Battlefield | Destination$ Graveyard | "
              "Execute$ DBReturn\n"
              "SVar:DBReturn:DB$ ChangeZone | Defined$ Self | Origin$ Graveyard | Destination$ Battlefield | "
              "AttachedTo$ Creature.sharesCreatureTypeWith TriggeredCardLKICopy\n"},
    // Magnetic Snuffler returning Blackblade Reforged (a limited equip cost and a plain one).
    {"snuffler",
     "Name:Test Snuffler\nManaCost:5\nTypes:Artifact Creature Construct\nPT:4/4\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigReturn\n"
     "SVar:TrigReturn:DB$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | ValidTgts$ Equipment.YouOwn | "
     "AttachedTo$ Self\n"},
    {"blackblade", "Name:Test Blackblade\nManaCost:2\nTypes:Legendary Artifact Equipment\n"
                   "K:Equip:3:Creature.YouCtrl+Legendary:legendary creature\nK:Equip:7\n"},
    // Konda's Banner: a real limit on what it can be attached to.
    {"banner", "Name:Test Banner\nManaCost:2\nTypes:Legendary Artifact Equipment\nK:Equip:2\n"
               "S:Mode$ CantAttach | ValidCard$ Card.Self | Target$ Creature.nonLegendary | Description$ CARDNAME can "
               "be attached only to a legendary creature.\n"},
    // Search the targeted player's library and take the card under the caster's control (Acquire).
    {"stealLibrary", "Name:Test Steal Library\nManaCost:1 B\nTypes:Sorcery\n"
                     "A:SP$ ChangeZone | Origin$ Library | Destination$ Battlefield | ValidTgts$ Opponent | "
                     "ChangeType$ Artifact | GainControl$ True\n"},
    // Take a creature from the targeted player's hand (Treacherous Urge).
    {"stealHand", "Name:Test Steal Hand\nManaCost:1 B\nTypes:Sorcery\n"
                  "A:SP$ ChangeZone | Origin$ Hand | Destination$ Battlefield | ValidTgts$ Opponent | "
                  "ChangeType$ Creature | GainControl$ True\n"},
    // Exile itself from the stack with three time counters (Arc Blade: the exile is a later link of the resolve).
    {"exileSelf", "Name:Test Exile Self\nManaCost:1 U\nTypes:Sorcery\n"
                  "A:SP$ GainLife | LifeAmount$ 1 | SubAbility$ DBExile\n"
                  "SVar:DBExile:DB$ ChangeZone | Origin$ Stack | Destination$ Exile | WithCountersType$ TIME | "
                  "WithCountersAmount$ 3\n"},
    // Exile a targeted creature card from a graveyard with two time counters (Suspend-like).
    {"exileGrave", "Name:Test Exile Grave\nManaCost:1 B\nTypes:Sorcery\n"
                   "A:SP$ ChangeZone | ValidTgts$ Creature | Origin$ Graveyard | Destination$ Exile | "
                   "WithCountersType$ TIME | WithCountersAmount$ 2\n"},
    // Pick a card from the caster's hand and exile it with two time counters (Alaundo-like).
    {"exileHand", "Name:Test Exile Hand\nManaCost:1 B\nTypes:Sorcery\n"
                  "A:SP$ ChangeZone | Origin$ Hand | Destination$ Exile | ChangeType$ Card | "
                  "WithCountersType$ TIME | WithCountersAmount$ 2\n"},
    // Exile a targeted permanent with two time counters (Suspend).
    {"suspendLike", "Name:Test Suspend Like\nManaCost:1 U\nTypes:Instant\n"
                    "A:SP$ ChangeZone | ValidTgts$ Creature | Origin$ Battlefield | Destination$ Exile | "
                    "WithCountersType$ TIME | WithCountersAmount$ 2 | RememberChanged$ True\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (const char *name : {"Test Aura", "Test Host", "Test Relic", "Test Steal Library", "Test Steal Hand",
                             "Test Exile Self", "Test Exile Grave", "Test Exile Hand", "Test Suspend Like", "Test Myth",
                             "Test Snuffler", "Test Blackblade", "Test Banner", "Test Reins"}) {
        for (int i = 0; i < 3; ++i) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class T8079AttachedToTest : public ::testing::Test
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

    static Server_Card *findIn(Server_Player *player, const char *zoneName, const QString &name)
    {
        for (Server_Card *card : zone(player, zoneName)->getCards()) {
            if (card->getName() == name) {
                return card;
            }
        }
        return nullptr;
    }

    /// The number of counters of @p type on @p card (0 when it has none).
    static int counterOf(const Server_Card *card, const QString &type)
    {
        const QString wanted = Server_Card::normalizeCounterType(type);
        const QMap<int, QString> types = card->getCounterTypes();
        for (auto it = types.cbegin(); it != types.cend(); ++it) {
            if (it.value() == wanted) {
                return card->getCounter(it.key());
            }
        }
        return 0;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static Response::ResponseCode arrowToPlayer(Server_Player *player, Server_Card *spell, Server_Player *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getPlayerId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static Response::ResponseCode arrowToCard(Server_Player *player, Server_Card *spell, Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static Event_PromptRequest requestOf(const GameEventStorage &ges)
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

    static Response::ResponseCode answer(Server_Player *player, const Event_PromptRequest &request, int option)
    {
        Command_PromptResponse reply;
        reply.set_prompt_id(request.prompt().prompt_id());
        reply.add_option(option);
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdPromptResponse(reply, rc, ges);
    }

    /// The option that names @p name, or -1.
    static int optionFor(const Event_PromptRequest &request, const QString &name)
    {
        for (int i = 0; i < request.prompt().options_size(); ++i) {
            if (QString::fromStdString(request.prompt().options(i).label()) == name) {
                return i;
            }
        }
        return -1;
    }

    static QString noticeText(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }

    /// Puts @p cardName from the hand onto the battlefield as a command, so its enters trigger is offered, and
    /// returns the offered trigger.
    Server_Card *enter(Server_Player *player, const QString &cardName)
    {
        Server_Card *card = put(player, cardName, ZoneNames::HAND);
        if (!card) {
            return nullptr;
        }
        CommandContainer container;
        container.set_game_id(1);
        Command_MoveCard *cmd = container.add_game_command()->MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(container.game_command(0), rc, ges), Response::RespOk);
        ges.sendToGame(game);
        for (Server_Card *offer : zone(player, ZoneNames::STACK)->getCards()) {
            if (offer->isOfferedTrigger()) {
                return offer;
            }
        }
        ADD_FAILURE() << "no trigger offered";
        return nullptr;
    }
};

TEST_F(T8079AttachedToTest, ASelectorHostIsReadByTheParser)
{
    auto supported = [](const char *script) {
        const rules::FaceSupport s =
            rules::checkSupport(rules::CardScript::parse(QString::fromLatin1(script)).faces[0]);
        for (const auto &a : s.abilities) {
            if (!a.supported) {
                return false;
            }
        }
        return !s.abilities.isEmpty();
    };
    EXPECT_TRUE(supported(kScripts[4][1]));
    EXPECT_FALSE(supported(kScripts[5][1]));
}

TEST_F(T8079AttachedToTest, ASelfReturnWithATriggeredTypeSelectorHostIsReadByTheParser)
{
    const rules::FaceSupport s =
        rules::checkSupport(rules::CardScript::parse(QString::fromLatin1(kScripts[6][1])).faces[0]);
    ASSERT_FALSE(s.abilities.isEmpty());
    for (const auto &a : s.abilities) {
        EXPECT_TRUE(a.supported);
    }
}

TEST_F(T8079AttachedToTest, TheCasterPicksTheCreatureTheReturnedAuraEntersAttachedTo)
{
    startGame();
    put(players[0], QStringLiteral("Test Aura"), ZoneNames::GRAVE);
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"));
    ASSERT_NE(bear, nullptr);
    put(players[1], QStringLiteral("Test Bear"));
    Server_Card *offer = enter(players[0], QStringLiteral("Test Myth"));
    ASSERT_NE(offer, nullptr);
    Server_Card *aura = findIn(players[0], ZoneNames::GRAVE, QStringLiteral("Test Aura"));
    ASSERT_NE(aura, nullptr);
    ASSERT_EQ(arrowToCard(players[0], offer, aura), Response::RespOk);
    GameEventStorage asked;
    ASSERT_EQ(resolve(players[0], offer, asked), Response::RespOk) << noticeText(asked).toStdString();
    const Event_PromptRequest request = requestOf(asked);
    // Two creatures of the caster can host it (the opponent's bear is not offered).
    ASSERT_EQ(request.prompt().options_size(), 2);
    const int pick = optionFor(request, QStringLiteral("Test Bear"));
    ASSERT_GE(pick, 0);
    ASSERT_EQ(answer(players[0], request, pick), Response::RespOk);
    Server_Card *returned = findIn(players[0], ZoneNames::TABLE, QStringLiteral("Test Aura"));
    ASSERT_NE(returned, nullptr);
    EXPECT_EQ(returned->getParentCard(), bear);
}

TEST_F(T8079AttachedToTest, ASelfReturnEntersAttachedToACreatureSharingATypeWithTheOneThatDied)
{
    startGame();
    Server_Card *reins = put(players[0], QStringLiteral("Test Reins"));
    Server_Card *dying = put(players[0], QStringLiteral("Test Bear"));
    Server_Card *twin = put(players[0], QStringLiteral("Test Bear"));
    Server_Card *other = put(players[0], QStringLiteral("Test Myth"));
    ASSERT_TRUE(reins && dying && twin && other);
    for (Server_Card *offer : zone(players[0], ZoneNames::STACK)->getCards()) {
        zone(players[0], ZoneNames::STACK)->removeCard(offer);
    }
    reins->setParentCard(dying);
    // The enchanted creature dies: the aura's trigger is offered.
    {
        CommandContainer container;
        container.set_game_id(1);
        Command_MoveCard *cmd = container.add_game_command()->MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(players[0]->getPlayerId());
        cmd->set_start_zone(ZoneNames::TABLE);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(dying->getId());
        cmd->set_target_player_id(players[0]->getPlayerId());
        cmd->set_target_zone(ZoneNames::GRAVE);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->processGameCommand(container.game_command(0), rc, ges), Response::RespOk);
        ges.sendToGame(game);
    }
    Server_Card *offer = nullptr;
    for (Server_Card *card : zone(players[0], ZoneNames::STACK)->getCards()) {
        if (card->isOfferedTrigger() && card->getName() == QLatin1String("Test Reins")) {
            offer = card;
        }
    }
    ASSERT_NE(offer, nullptr);
    // State-based actions put the unattached aura into the graveyard (unless the server already did).
    if (!findIn(players[0], ZoneNames::GRAVE, QStringLiteral("Test Reins"))) {
        CardToMove move;
        move.set_card_id(reins->getId());
        GameEventStorage ges;
        ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::TABLE), {&move},
                                       zone(players[0], ZoneNames::GRAVE), 0, 0),
                  Response::RespOk);
    }
    GameEventStorage ges;
    const Response::ResponseCode code = resolve(players[0], offer, ges);
    if (code != Response::RespOk) {
        const std::string why = "DBG code " + std::to_string(int(code)) + " " + noticeText(ges).toStdString();
        ADD_FAILURE_AT(why.c_str(), 1);
        return;
    }
    Event_PromptRequest request = requestOf(ges);
    if (request.prompt().options_size() > 0) {
        // Only the bear shares a type with the one that died; the golem does not.
        EXPECT_EQ(optionFor(request, QStringLiteral("Test Myth")), -1);
        ASSERT_EQ(answer(players[0], request, 0), Response::RespOk);
    }
    Server_Card *back = findIn(players[0], ZoneNames::TABLE, QStringLiteral("Test Reins"));
    ASSERT_NE(back, nullptr);
    EXPECT_EQ(back->getParentCard(), twin);
}

} // namespace
