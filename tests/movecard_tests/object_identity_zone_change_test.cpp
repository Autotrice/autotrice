/** @file object_identity_zone_change_test.cpp
 *  @brief CR 400.7 across zone changes: trigger sources, leaves-trigger exiled-with hosts, champion token copies and
 *         blinks, and Animate Dead's graveyard host. Made-up scripts in Forge syntax.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_effect_statics.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_sba.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QCoreApplication>
#include <QEvent>
#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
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
    {"grave",
     "Name:Test Grave Aura\nManaCost:1 B\nTypes:Enchantment Aura\n"
     "K:Enchant:Creature.inZoneGraveyard:creature card in a graveyard\n"},
    {"plains", "Name:Test Plains\nTypes:Basic Land Plains\n"},
    // The Genju cycle shape: the Aura watches its enchanted land die, then returns itself (StrictlySelf) from the
    // graveyard to hand.
    {"genju",
     "Name:Test Genju\nManaCost:W\nTypes:Enchantment Aura\nK:Enchant:Plains\n"
     "T:Mode$ ChangesZone | ValidCard$ Card.EnchantedBy | Origin$ Battlefield | Destination$ Graveyard | "
     "TriggerZones$ Battlefield | Execute$ TrigReturnOwner | TriggerDescription$ When enchanted Plains is put into "
     "a graveyard, return CARDNAME from your graveyard to your hand.\n"
     "SVar:TrigReturnOwner:DB$ ChangeZone | Hidden$ True | ChangeType$ Card.StrictlySelf | DefinedPlayer$ You | "
     "Origin$ Graveyard | Destination$ Hand | Mandatory$ True\n"},
    {"hero", "Name:Test Changeling Hero\nManaCost:1\nTypes:Creature Shapeshifter\nPT:4/4\nK:Champion:Kithkin\n"},
    {"lucius",
     "Name:Test Lucius\nManaCost:3 B\nTypes:Creature Human\nPT:5/3\n"
     "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Card.Self | Execute$ TrigExile\n"
     "SVar:TrigExile:DB$ ChangeZone | Defined$ TriggeredNewCardLKICopy | Origin$ Graveyard | Destination$ Exile | "
     "SubAbility$ DBEffect\n"
     "SVar:DBEffect:DB$ Effect | ValidTgts$ Creature.OppCtrl | Triggers$ ComeBack | ImprintCards$ ThisTargetedCard | "
     "Duration$ Permanent | ForgetOnMoved$ Exile | RememberObjects$ TriggeredCard\n"
     "SVar:ComeBack:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Any | ValidCard$ Card.IsImprinted | "
     "Execute$ TrigReturn | TriggerZones$ Command | TriggerController$ TriggeredCardController\n"
     "SVar:TrigReturn:DB$ ChangeZone | Origin$ Exile | Destination$ Battlefield | Defined$ Remembered | "
     "SubAbility$ ExileSelf\n"
     "SVar:ExileSelf:DB$ ChangeZone | Origin$ Command | Destination$ Exile | Defined$ Self\n"},
    {"kithkin", "Name:Test Kithkin\nManaCost:1\nTypes:Creature Kithkin\nPT:1/1\n"},
    {"duplicate",
     "Name:Test Duplicate\nManaCost:1 U\nTypes:Sorcery\n"
     "A:SP$ CopyPermanent | ValidTgts$ Creature | TokenTapped$ False\n"},
    {"copy_trigger",
     "Name:Test Copy Trigger\nManaCost:U\nTypes:Instant\n"
     "A:SP$ CopySpellAbility | ValidTgts$ Card | TargetType$ Triggered\n"},
    {"gain_life",
     "Name:Test Gain Life\nManaCost:W\nTypes:Instant\n"
     "A:SP$ GainLife | LifeAmount$ 1\n"},
    // Animate Dead's shape: enter attached to a card in a graveyard, return it under the Aura's controller,
    // attach to it, and swap the enchant restriction.
    {"reanimate",
     "Name:Test Reanimate\nManaCost:1 B\nTypes:Enchantment Aura\n"
     "K:Enchant:Creature.inZoneGraveyard:creature card in a graveyard\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | IsPresent$ "
     "Card.StrictlySelf | Execute$ TrigReanimate\n"
     "SVar:TrigReanimate:DB$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | Defined$ Enchanted | "
     "RememberChanged$ True | GainControl$ True | SubAbility$ DBAnimate\n"
     "SVar:DBAnimate:DB$ Animate | Defined$ Self | Keywords$ Enchant:Creature.IsRemembered:creature put onto the "
     "battlefield with CARDNAME | RemoveKeywords$ Enchant:Creature.inZoneGraveyard:creature card in a graveyard | "
     "Duration$ Permanent | SubAbility$ DBAttach\n"
     "SVar:DBAttach:DB$ Attach | Defined$ Remembered | SubAbility$ DBDelay\n"
     "SVar:DBDelay:DB$ DelayedTrigger | Mode$ ChangesZone | ValidCard$ Card.Self | Origin$ Battlefield | "
     "Execute$ TrigSacrifice | RememberObjects$ RememberedLKI\n"
     "SVar:TrigSacrifice:DB$ SacrificeAll | Defined$ DelayTriggerRememberedLKI\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 3; ++i) {
        for (const char *name : {"Test Genju", "Test Changeling Hero", "Test Kithkin", "Test Duplicate",
                                 "Test Copy Trigger", "Test Gain Life", "Test Reanimate", "Test Grave Aura",
                                 "Test Lucius", "Test Bear"}) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 12; ++i) {
        deck.addCard("Test Plains", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ObjectIdentityZoneChangeTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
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

    static QList<Server_Card *> offersOn(Server_Player *player)
    {
        QList<Server_Card *> result;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                result.append(card);
            }
        }
        return result;
    }

    static Server_Card *findIn(Server_Player *player, const char *zoneName, const QString &name)
    {
        for (Server_Card *c : zone(player, zoneName)->getCards()) {
            if (c->getName() == name) {
                return c;
            }
        }
        return nullptr;
    }

    /// Moves the first card called @p name from library to @p zone without running a command.
    static Server_Card *put(Server_Player *player, const QString &name, const char *zoneName)
    {
        Server_CardZone *deck = zone(player, ZoneNames::DECK);
        Server_CardZone *to = zone(player, zoneName);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                const QList<Server_Card *> before = to->getCards();
                CardToMove move;
                move.set_card_id(i);
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, int(before.size()), 0), Response::RespOk);
                for (Server_Card *card : to->getCards()) {
                    if (!before.contains(card)) {
                        return card;
                    }
                }
                return nullptr;
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode code = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return code;
    }

    /// Puts @p name from the library into hand, then plays it onto the battlefield through a move command.
    Server_Card *enter(Server_Player *player, const QString &name)
    {
        Server_Card *inHand = findIn(player, ZoneNames::HAND, name);
        if (!inHand) {
            inHand = put(player, name, ZoneNames::HAND);
        }
        if (!inHand) {
            return nullptr;
        }
        return move(player, inHand, ZoneNames::TABLE);
    }

    /// Moves @p card to @p toZone under @p player's control through a client command (so triggers and SBAs run).
    Server_Card *move(Server_Player *player, Server_Card *card, const char *toZone, Server_Player *toPlayer = nullptr)
    {
        if (!toPlayer) {
            toPlayer = player;
        }
        const QList<Server_Card *> before = zone(toPlayer, toZone)->getCards();
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(card->getZone()->getName().toStdString());
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(toPlayer->getPlayerId());
        cmd->set_target_zone(toZone);
        cmd->set_x(0);
        cmd->set_y(0);
        EXPECT_EQ(send(player, command), Response::RespOk);
        for (Server_Card *moved : zone(toPlayer, toZone)->getCards()) {
            if (!before.contains(moved)) {
                return moved;
            }
        }
        return nullptr;
    }

    static Response::ResponseCode attachCard(Server_Player *player, Server_Card *card, Server_Card *host)
    {
        Command_AttachCard cmd;
        cmd.set_start_zone(ZoneNames::TABLE);
        cmd.set_card_id(card->getId());
        cmd.set_target_player_id(host->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(ZoneNames::TABLE);
        cmd.set_target_card_id(host->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdAttachCard(cmd, rc, ges);
    }

    static Response::ResponseCode arrowTo(Server_Player *player,
                                          const Server_Card *spell,
                                          const Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(spell->getZone()->getName().toStdString());
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    Response::ResponseCode resolve(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        return send(player, command);
    }

    Response::ResponseCode undoResolve(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        return send(player, command);
    }

    static bool moveDirect(Server_Player *player,
                           Server_Player *toPlayer,
                           Server_Card *card,
                           const char *fromZone,
                           const char *toZone)
    {
        CardToMove move;
        move.set_card_id(card->getId());
        GameEventStorage ges;
        return player->moveCard(ges, zone(player, fromZone), {&move}, zone(toPlayer, toZone), 0, 0) ==
               Response::RespOk;
    }

    /// Answers every open prompt with its first option, or declines the first one.
    void answerPrompts(Server_Player *player, bool decline = false)
    {
        for (int guard = 0; game->getPendingResolve() && guard < 10; ++guard) {
            Command_PromptResponse cmd;
            cmd.set_prompt_id(game->getPendingResolve()->promptId);
            cmd.add_option(decline ? 1 : 0);
            ResponseContainer response(0);
            GameEventStorage ges;
            const auto code = player->cmdPromptResponse(cmd, response, ges);
            EXPECT_EQ(code, Response::RespOk);
            ges.sendToGame(game);
            if (code != Response::RespOk) {
                break;
            }
        }
    }

    Server_Card *createToken(Server_Player *player, const QString &name, const QString &pt = QString())
    {
        const QList<Server_Card *> before = zone(player, ZoneNames::TABLE)->getCards();
        GameCommand command;
        auto *create = command.MutableExtension(Command_CreateToken::ext);
        create->set_zone(ZoneNames::TABLE);
        create->set_card_name(name.toStdString());
        create->set_pt(pt.toStdString());
        create->set_destroy_on_zone_change(true);
        create->set_count(1);
        EXPECT_EQ(send(player, command), Response::RespOk);
        for (Server_Card *card : zone(player, ZoneNames::TABLE)->getCards()) {
            if (!before.contains(card)) {
                return card;
            }
        }
        return nullptr;
    }
};

} // namespace

TEST_F(ObjectIdentityZoneChangeTest, GenjuReturnsItselfFromTheGraveyardNotTheDeadLand)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *genju = put(p, "Test Genju", ZoneNames::TABLE);
    Server_Card *land = put(p, "Test Plains", ZoneNames::TABLE);
    ASSERT_NE(genju, nullptr);
    ASSERT_NE(land, nullptr);
    ASSERT_EQ(attachCard(p, genju, land), Response::RespOk);

    ASSERT_NE(move(p, land, ZoneNames::GRAVE), nullptr);
    ASSERT_EQ(findIn(p, ZoneNames::GRAVE, "Test Genju"), genju) << "the Aura left the battlefield with its land";
    const QList<Server_Card *> offers = offersOn(p);
    ASSERT_FALSE(offers.isEmpty());
    Server_Card *offer = offers.first();
    ASSERT_EQ(resolve(p, offer), Response::RespOk);
    answerPrompts(p);
    EXPECT_EQ(findIn(p, ZoneNames::HAND, "Test Genju"), genju) << "the Genju returned to hand";
    EXPECT_EQ(findIn(p, ZoneNames::GRAVE, "Test Genju"), nullptr);
    EXPECT_EQ(findIn(p, ZoneNames::GRAVE, "Test Plains"), land) << "the dead land stays in the graveyard";
    EXPECT_EQ(findIn(p, ZoneNames::HAND, "Test Plains"), nullptr);
}

TEST_F(ObjectIdentityZoneChangeTest, ChampionTokenCopyReturnsTheChampionedCard)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *kithkin = put(p, "Test Kithkin", ZoneNames::TABLE);
    ASSERT_NE(kithkin, nullptr);
    // A token that is a copy of Test Changeling Hero: it exists only on the battlefield (CR 111.7).
    Server_Card *hero = createToken(p, "Test Changeling Hero", "4/4");
    ASSERT_NE(hero, nullptr);
    ASSERT_TRUE(hero->getDestroyOnZoneChange());
    hero->setCopyOf(QStringLiteral("Test Changeling Hero"));
    ASSERT_EQ(offersOn(p).size(), 1);
    Server_Card *enterOffer = offersOn(p).first();
    ASSERT_EQ(resolve(p, enterOffer), Response::RespOk);
    answerPrompts(p);
    EXPECT_TRUE(offersOn(p).isEmpty());
    EXPECT_FALSE(zone(p, ZoneNames::TABLE)->getCards().contains(kithkin));
    EXPECT_TRUE(zone(p, ZoneNames::TABLE)->getCards().contains(hero));
    ASSERT_NE(findIn(p, ZoneNames::EXILE, "Test Kithkin"), nullptr);

    // The token copy leaves the battlefield: it ceases to exist, and its leaves trigger still returns the exiled card.
    GameCommand leave;
    auto *cmd = leave.MutableExtension(Command_MoveCard::ext);
    cmd->set_start_player_id(p->getPlayerId());
    cmd->set_start_zone(ZoneNames::TABLE);
    cmd->mutable_cards_to_move()->add_card()->set_card_id(hero->getId());
    cmd->set_target_player_id(p->getPlayerId());
    cmd->set_target_zone(ZoneNames::GRAVE);
    cmd->set_x(0);
    cmd->set_y(0);
    ASSERT_EQ(send(p, leave), Response::RespOk);
    ASSERT_FALSE(offersOn(p).isEmpty());
    Server_Card *leaveOffer = offersOn(p).last();
    ASSERT_EQ(resolve(p, leaveOffer), Response::RespOk);
    answerPrompts(p);
    EXPECT_NE(findIn(p, ZoneNames::TABLE, "Test Kithkin"), nullptr) << "the championed card came back";
    EXPECT_EQ(findIn(p, ZoneNames::EXILE, "Test Kithkin"), nullptr);
}

TEST_F(ObjectIdentityZoneChangeTest, ChampionThatWasBlinkedStillReturnsTheChampionedCard)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *kithkin = enter(p, "Test Kithkin");
    Server_Card *hero = enter(p, "Test Changeling Hero");
    ASSERT_NE(kithkin, nullptr);
    ASSERT_NE(hero, nullptr);
    ASSERT_EQ(offersOn(p).size(), 1);
    ASSERT_EQ(resolve(p, offersOn(p).first()), Response::RespOk);
    answerPrompts(p);
    ASSERT_TRUE(zone(p, ZoneNames::TABLE)->getCards().contains(hero));
    ASSERT_NE(findIn(p, ZoneNames::EXILE, "Test Kithkin"), nullptr);

    // Blink the champion: leave, then return before the leaves trigger resolves.
    ASSERT_NE(move(p, hero, ZoneNames::EXILE), nullptr);
    ASSERT_FALSE(offersOn(p).isEmpty());
    Server_Card *leaveOffer = offersOn(p).last();
    ASSERT_NE(move(p, findIn(p, ZoneNames::EXILE, "Test Changeling Hero"), ZoneNames::TABLE), nullptr);
    ASSERT_EQ(offersOn(p).size(), 2); // the leaves offer and the new enters offer
    ASSERT_EQ(resolve(p, leaveOffer), Response::RespOk);
    answerPrompts(p);
    EXPECT_NE(findIn(p, ZoneNames::TABLE, "Test Kithkin"), nullptr) << "the championed card came back";
    EXPECT_EQ(findIn(p, ZoneNames::EXILE, "Test Kithkin"), nullptr);
}

namespace
{
bool hasUnattachedAuraFinding(Server_Game *game, const rules::CardScriptLibrary &library, const Server_Card *aura)
{
    for (const SbaFinding &finding : computeAdvisorySbas(game, library)) {
        if (finding.kind == SbaFinding::UnattachedAura && finding.cardIds.contains(aura->getId())) {
            return true;
        }
    }
    return false;
}
} // namespace

TEST_F(ObjectIdentityZoneChangeTest, AnimateDeadGraveyardHostLeavingAndReturningIsANewObject)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *dead = put(players[1], "Test Bear", ZoneNames::GRAVE);
    Server_Card *aura = put(p, "Test Grave Aura", ZoneNames::STACK);
    ASSERT_NE(dead, nullptr);
    ASSERT_NE(aura, nullptr);
    ASSERT_EQ(arrowTo(p, aura, dead), Response::RespOk);
    ASSERT_EQ(resolve(p, aura), Response::RespOk);
    Server_Card *onTable = findIn(p, ZoneNames::TABLE, "Test Grave Aura");
    ASSERT_NE(onTable, nullptr);
    ASSERT_EQ(onTable->getEnchantedGraveCardId(), dead->getId());
    ASSERT_EQ(onTable->getEnchantedGraveZoneChanges(), dead->getZoneChanges());
    EXPECT_FALSE(hasUnattachedAuraFinding(game, server.library, onTable));

    // Leave the graveyard and come back before the next check: a new object (CR 400.7), so the Aura no longer
    // enchants it even though the card has the same id.
    const int deadChanges = dead->getZoneChanges();
    ASSERT_TRUE(moveDirect(players[1], players[1], dead, ZoneNames::GRAVE, ZoneNames::EXILE));
    ASSERT_TRUE(moveDirect(players[1], players[1], dead, ZoneNames::EXILE, ZoneNames::GRAVE));
    EXPECT_NE(dead->getZoneChanges(), deadChanges);
    EXPECT_TRUE(hasUnattachedAuraFinding(game, server.library, onTable));
    GameEventStorage ges;
    runAdvisorySbas(game, server.library, ges, false);
    EXPECT_EQ(findIn(p, ZoneNames::TABLE, "Test Grave Aura"), nullptr) << "the Aura went to the graveyard";
    EXPECT_EQ(findIn(p, ZoneNames::GRAVE, "Test Grave Aura"), onTable);
    EXPECT_NE(findIn(players[1], ZoneNames::GRAVE, "Test Bear"), nullptr);
}

TEST_F(ObjectIdentityZoneChangeTest, AnimateDeadUndoAndSecondResolveKeepTheGraveyardHost)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *dead = put(players[1], "Test Bear", ZoneNames::GRAVE);
    Server_Card *aura = put(p, "Test Reanimate", ZoneNames::STACK);
    ASSERT_NE(dead, nullptr);
    ASSERT_NE(aura, nullptr);
    ASSERT_EQ(arrowTo(p, aura, dead), Response::RespOk);
    ASSERT_EQ(resolve(p, aura), Response::RespOk);
    const QList<Server_Card *> offers = offersOn(p);
    ASSERT_EQ(offers.size(), 1);
    Server_Card *offer = offers.first();
    ASSERT_EQ(resolve(p, offer), Response::RespOk);
    answerPrompts(p);
    Server_Card *brought = findIn(p, ZoneNames::TABLE, "Test Bear");
    ASSERT_NE(brought, nullptr) << "the creature returned under the Aura's controller";
    Server_Card *animated = findIn(p, ZoneNames::TABLE, "Test Reanimate");
    ASSERT_NE(animated, nullptr);
    EXPECT_EQ(animated->getParentCard(), brought);
    EXPECT_EQ(animated->getEnchantedGraveCardId(), -1);

    ASSERT_EQ(undoResolve(p), Response::RespOk);
    Server_Card *backInGrave = findIn(players[1], ZoneNames::GRAVE, "Test Bear");
    ASSERT_NE(backInGrave, nullptr) << "undo put the creature back in its owner's graveyard";
    animated = findIn(p, ZoneNames::TABLE, "Test Reanimate");
    ASSERT_NE(animated, nullptr);
    EXPECT_EQ(animated->getParentCard(), nullptr);
    EXPECT_EQ(animated->getEnchantedGraveCardId(), backInGrave->getId()) << "the Aura names the card's current id";
    EXPECT_EQ(animated->getEnchantedGraveOwnerId(), players[1]->getPlayerId());
    EXPECT_EQ(animated->getEnchantedGraveZoneChanges(), backInGrave->getZoneChanges());
    EXPECT_FALSE(hasUnattachedAuraFinding(game, server.library, animated));
    ASSERT_FALSE(offersOn(p).isEmpty());
    ASSERT_EQ(resolve(p, offersOn(p).first()), Response::RespOk);
    answerPrompts(p);
    EXPECT_NE(findIn(p, ZoneNames::TABLE, "Test Bear"), nullptr) << "the second resolve finds the card again";
    EXPECT_EQ(findIn(players[1], ZoneNames::GRAVE, "Test Bear"), nullptr);
}

TEST_F(ObjectIdentityZoneChangeTest, AnimateDeadMovedByHandToAnotherCreatureIsReported)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *dead = put(players[1], "Test Bear", ZoneNames::GRAVE);
    Server_Card *aura = put(p, "Test Reanimate", ZoneNames::STACK);
    ASSERT_NE(dead, nullptr);
    ASSERT_NE(aura, nullptr);
    ASSERT_EQ(arrowTo(p, aura, dead), Response::RespOk);
    ASSERT_EQ(resolve(p, aura), Response::RespOk);
    ASSERT_EQ(offersOn(p).size(), 1);
    ASSERT_EQ(resolve(p, offersOn(p).first()), Response::RespOk);
    answerPrompts(p);
    Server_Card *animated = findIn(p, ZoneNames::TABLE, "Test Reanimate");
    ASSERT_NE(animated, nullptr);
    Server_Card *otherBear = enter(p, "Test Bear");
    ASSERT_NE(otherBear, nullptr);
    ASSERT_NE(otherBear, animated->getParentCard());
    ASSERT_EQ(attachCard(p, animated, otherBear), Response::RespOk);
    EXPECT_TRUE(hasUnattachedAuraFinding(game, server.library, animated))
        << "the swapped enchant only allows the remembered creature, not another one";
}

TEST_F(ObjectIdentityZoneChangeTest, DiesTriggerCardExiledInResponseIsNotRemembered)
{
    startGame();
    Server_Player *p0 = players[0];
    Server_Player *p1 = players[1];
    Server_Card *lucius = enter(p0, "Test Lucius");
    Server_Card *bear = enter(p1, "Test Bear");
    ASSERT_NE(lucius, nullptr);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(move(p0, lucius, ZoneNames::GRAVE), nullptr);
    const QList<Server_Card *> offers = offersOn(p0);
    ASSERT_EQ(offers.size(), 1);
    Server_Card *offer = offers.first();

    // The opponent exiles the card from the graveyard in response to its dies trigger.
    ASSERT_NE(move(p0, findIn(p0, ZoneNames::GRAVE, "Test Lucius"), ZoneNames::EXILE), nullptr);
    ASSERT_NE(findIn(p0, ZoneNames::EXILE, "Test Lucius"), nullptr);
    ASSERT_EQ(arrowTo(p0, offer, bear), Response::RespOk);
    ASSERT_EQ(resolve(p0, offer), Response::RespOk);
    answerPrompts(p0);

    // The targeted creature leaves: the effect remembers no card, so the exiled card stays exiled.
    ASSERT_NE(move(p1, bear, ZoneNames::GRAVE), nullptr);
    for (Server_Card *each : offersOn(p1)) {
        ASSERT_EQ(resolve(p1, each), Response::RespOk);
        answerPrompts(p1);
    }
    EXPECT_EQ(findIn(p0, ZoneNames::TABLE, "Test Lucius"), nullptr) << "the exiled card did not return";
    EXPECT_NE(findIn(p0, ZoneNames::EXILE, "Test Lucius"), nullptr);
}

TEST_F(ObjectIdentityZoneChangeTest, AnimateDeadAuraGoesToGraveyardWhenItsGraveyardCardIsExiledInResponse)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *dead = put(players[1], "Test Bear", ZoneNames::GRAVE);
    Server_Card *aura = put(p, "Test Reanimate", ZoneNames::STACK);
    ASSERT_NE(dead, nullptr);
    ASSERT_NE(aura, nullptr);
    ASSERT_EQ(arrowTo(p, aura, dead), Response::RespOk);
    ASSERT_EQ(resolve(p, aura), Response::RespOk);
    ASSERT_EQ(offersOn(p).size(), 1);
    Server_Card *animated = findIn(p, ZoneNames::TABLE, "Test Reanimate");
    ASSERT_NE(animated, nullptr);
    ASSERT_EQ(animated->getEnchantedGraveCardId(), dead->getId());

    ASSERT_NE(move(players[1], dead, ZoneNames::EXILE), nullptr);
    EXPECT_EQ(findIn(p, ZoneNames::TABLE, "Test Reanimate"), nullptr) << "the Aura was put into its graveyard";
    EXPECT_EQ(findIn(p, ZoneNames::GRAVE, "Test Reanimate"), animated);
    EXPECT_EQ(findIn(p, ZoneNames::TABLE, "Test Bear"), nullptr);
    EXPECT_EQ(findIn(players[1], ZoneNames::GRAVE, "Test Bear"), nullptr);
}

TEST_F(ObjectIdentityZoneChangeTest, GenjuUndoAndSecondResolveReturnItFromTheGraveyard)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *genju = put(p, "Test Genju", ZoneNames::TABLE);
    Server_Card *land = put(p, "Test Plains", ZoneNames::TABLE);
    ASSERT_NE(genju, nullptr);
    ASSERT_NE(land, nullptr);
    ASSERT_EQ(attachCard(p, genju, land), Response::RespOk);

    ASSERT_NE(move(p, land, ZoneNames::GRAVE), nullptr);
    ASSERT_EQ(findIn(p, ZoneNames::GRAVE, "Test Genju"), genju);
    const int genjuGraveZc = genju->getZoneChanges();
    ASSERT_EQ(offersOn(p).size(), 1);
    Server_Card *offer = offersOn(p).first();
    ASSERT_EQ(resolve(p, offer), Response::RespOk);
    answerPrompts(p);
    ASSERT_EQ(findIn(p, ZoneNames::HAND, "Test Genju"), genju);

    ASSERT_EQ(undoResolve(p), Response::RespOk);
    ASSERT_EQ(findIn(p, ZoneNames::GRAVE, "Test Genju"), genju);
    EXPECT_EQ(genju->getZoneChanges(), genjuGraveZc);
    ASSERT_EQ(offersOn(p).size(), 1);
    ASSERT_EQ(resolve(p, offersOn(p).first()), Response::RespOk);
    answerPrompts(p);
    EXPECT_EQ(findIn(p, ZoneNames::HAND, "Test Genju"), genju) << "second resolve still returns Genju";
    EXPECT_EQ(findIn(p, ZoneNames::GRAVE, "Test Plains"), land);
}

TEST_F(ObjectIdentityZoneChangeTest, CopyingDepartedGenjuTriggerReturnsItToHand)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *genju = put(p, "Test Genju", ZoneNames::TABLE);
    Server_Card *land = put(p, "Test Plains", ZoneNames::TABLE);
    ASSERT_NE(genju, nullptr);
    ASSERT_NE(land, nullptr);
    ASSERT_EQ(attachCard(p, genju, land), Response::RespOk);

    ASSERT_NE(move(p, land, ZoneNames::GRAVE), nullptr);
    ASSERT_EQ(findIn(p, ZoneNames::GRAVE, "Test Genju"), genju);
    ASSERT_EQ(offersOn(p).size(), 1);
    Server_Card *offer = offersOn(p).first();

    Server_Card *copier = put(p, "Test Copy Trigger", ZoneNames::STACK);
    ASSERT_NE(copier, nullptr);
    ASSERT_EQ(arrowTo(p, copier, offer), Response::RespOk);
    ASSERT_EQ(resolve(p, copier), Response::RespOk);
    answerPrompts(p);

    ASSERT_EQ(offersOn(p).size(), 2);
    Server_Card *copy = offersOn(p).last();
    ASSERT_NE(copy, offer);
    EXPECT_TRUE(copy->isOfferedSourceOnBattlefield());
    ASSERT_EQ(resolve(p, copy), Response::RespOk);
    answerPrompts(p);
    EXPECT_EQ(findIn(p, ZoneNames::HAND, "Test Genju"), genju) << "the copy returned Genju to hand";
    EXPECT_EQ(findIn(p, ZoneNames::GRAVE, "Test Plains"), land);
}

TEST_F(ObjectIdentityZoneChangeTest, ChampionTokenCopyUndoAndDeletedTokenStillReturnChampionedCard)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *kithkin = put(p, "Test Kithkin", ZoneNames::TABLE);
    ASSERT_NE(kithkin, nullptr);
    Server_Card *hero = createToken(p, "Test Changeling Hero", "4/4");
    ASSERT_NE(hero, nullptr);
    hero->setCopyOf(QStringLiteral("Test Changeling Hero"));
    ASSERT_EQ(offersOn(p).size(), 1);
    ASSERT_EQ(resolve(p, offersOn(p).first()), Response::RespOk);
    answerPrompts(p);
    ASSERT_NE(findIn(p, ZoneNames::EXILE, "Test Kithkin"), nullptr);

    GameCommand leave;
    auto *cmd = leave.MutableExtension(Command_MoveCard::ext);
    cmd->set_start_player_id(p->getPlayerId());
    cmd->set_start_zone(ZoneNames::TABLE);
    cmd->mutable_cards_to_move()->add_card()->set_card_id(hero->getId());
    cmd->set_target_player_id(p->getPlayerId());
    cmd->set_target_zone(ZoneNames::GRAVE);
    cmd->set_x(0);
    cmd->set_y(0);
    ASSERT_EQ(send(p, leave), Response::RespOk);
    ASSERT_EQ(offersOn(p).size(), 1);
    ASSERT_EQ(resolve(p, offersOn(p).first()), Response::RespOk);
    answerPrompts(p);
    ASSERT_NE(findIn(p, ZoneNames::TABLE, "Test Kithkin"), nullptr);

    // Undo the leaves trigger, then flush deferred deletes so the retired token object is gone before re-resolve.
    ASSERT_EQ(undoResolve(p), Response::RespOk);
    ASSERT_NE(findIn(p, ZoneNames::EXILE, "Test Kithkin"), nullptr);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    ASSERT_EQ(offersOn(p).size(), 1);
    Server_Card *leaveOffer = offersOn(p).first();
    ASSERT_EQ(resolve(p, leaveOffer), Response::RespOk);
    answerPrompts(p);
    EXPECT_NE(findIn(p, ZoneNames::TABLE, "Test Kithkin"), nullptr) << "re-resolve still returned the exiled card";
    EXPECT_EQ(findIn(p, ZoneNames::EXILE, "Test Kithkin"), nullptr);
}

TEST_F(ObjectIdentityZoneChangeTest, CopyingRetiredTokenChampionTriggerReturnsChampionedCard)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *kithkin = put(p, "Test Kithkin", ZoneNames::TABLE);
    ASSERT_NE(kithkin, nullptr);
    Server_Card *hero = createToken(p, "Test Changeling Hero", "4/4");
    ASSERT_NE(hero, nullptr);
    hero->setCopyOf(QStringLiteral("Test Changeling Hero"));
    ASSERT_EQ(offersOn(p).size(), 1);
    ASSERT_EQ(resolve(p, offersOn(p).first()), Response::RespOk);
    answerPrompts(p);
    ASSERT_NE(findIn(p, ZoneNames::EXILE, "Test Kithkin"), nullptr);

    GameCommand leave;
    auto *cmd = leave.MutableExtension(Command_MoveCard::ext);
    cmd->set_start_player_id(p->getPlayerId());
    cmd->set_start_zone(ZoneNames::TABLE);
    cmd->mutable_cards_to_move()->add_card()->set_card_id(hero->getId());
    cmd->set_target_player_id(p->getPlayerId());
    cmd->set_target_zone(ZoneNames::GRAVE);
    cmd->set_x(0);
    cmd->set_y(0);
    ASSERT_EQ(send(p, leave), Response::RespOk);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    ASSERT_EQ(offersOn(p).size(), 1);
    Server_Card *offer = offersOn(p).first();

    Server_Card *copier = put(p, "Test Copy Trigger", ZoneNames::STACK);
    ASSERT_NE(copier, nullptr);
    ASSERT_EQ(arrowTo(p, copier, offer), Response::RespOk);
    ASSERT_EQ(resolve(p, copier), Response::RespOk);
    answerPrompts(p);
    ASSERT_EQ(offersOn(p).size(), 2);
    Server_Card *copy = offersOn(p).last();
    ASSERT_EQ(resolve(p, copy), Response::RespOk);
    answerPrompts(p);
    EXPECT_NE(findIn(p, ZoneNames::TABLE, "Test Kithkin"), nullptr) << "copy returned the exiled card";
    EXPECT_EQ(findIn(p, ZoneNames::EXILE, "Test Kithkin"), nullptr);
}

TEST_F(ObjectIdentityZoneChangeTest, AnimateDeadUnrelatedUndoDoesNotRebindNewGraveyardObject)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *dead = put(players[1], "Test Bear", ZoneNames::GRAVE);
    Server_Card *aura = put(p, "Test Grave Aura", ZoneNames::STACK);
    ASSERT_NE(dead, nullptr);
    ASSERT_NE(aura, nullptr);
    ASSERT_EQ(arrowTo(p, aura, dead), Response::RespOk);
    ASSERT_EQ(resolve(p, aura), Response::RespOk);
    Server_Card *onTable = findIn(p, ZoneNames::TABLE, "Test Grave Aura");
    ASSERT_NE(onTable, nullptr);

    ASSERT_TRUE(moveDirect(players[1], players[1], dead, ZoneNames::GRAVE, ZoneNames::EXILE));
    ASSERT_TRUE(moveDirect(players[1], players[1], dead, ZoneNames::EXILE, ZoneNames::GRAVE));
    ASSERT_TRUE(hasUnattachedAuraFinding(game, server.library, onTable));

    Server_Card *unrelated = put(p, "Test Gain Life", ZoneNames::STACK);
    ASSERT_NE(unrelated, nullptr);
    ASSERT_EQ(resolve(p, unrelated), Response::RespOk);
    ASSERT_EQ(undoResolve(p), Response::RespOk);
    EXPECT_TRUE(hasUnattachedAuraFinding(game, server.library, onTable))
        << "an unrelated undo must not re-bind the Aura to the new graveyard object";
}
