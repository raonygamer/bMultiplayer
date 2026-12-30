#pragma once

#include <multiplayer/Export.hpp>

#include <foundry/Network.hpp>
#include <multiplayer/platform/Endpoint.hpp>
#include <multiplayer/session/ChatLog.hpp>
#include <multiplayer/session/Invitation.hpp>
#include <multiplayer/session/Prediction.hpp>
#include <multiplayer/session/Replication.hpp>
#include <multiplayer/session/Sharing.hpp>
#include <multiplayer/session/VoiceInbox.hpp>

namespace multiplayer::session
{
    namespace net = foundry::network; ///< Runtime-owned transport.

    /// Persistent local moderation entry. Only the authenticated key governs admission.
    struct BlockedPlayer
    {
        net::Fingerprint Key; ///< Identity presented when the host issued the ban.
        std::string Name;     ///< Printable callsign at removal, if already received.
    };

    /// Host-routed eight-player session. All network work is bounded and nonblocking.
    class MULTIPLAYER_API Session final : public API
    {
    public:
        /// @param contexts Runtime registry for this process.
        /// @param self Stable loader identity through shutdown.
        /// @param banFile Private host moderation file. Empty keeps the list in memory.
        /// @param credential Optional profile credential. Otherwise open the current installation on first protected use.
        Session(net::NetworkContextRegistry& contexts, const foundry::ModIdentity& self, std::filesystem::path banFile = {}, std::optional<net::NetworkIdentity> credential = {});
        /// @param packages Exact running installation. A change terminates the previous session.
        void SetInstallation(const protocol::Compatibility& packages);
        /// @copydoc API::GetMismatch
        std::string_view GetMismatch() const noexcept override;
        /// @param address Interface for both sockets.
        /// @param port Service port, zero for ephemeral.
        /// @param name Listing title.
        /// @return True after binding with no local client.
        bool StartDedicated(std::string_view address, std::uint16_t port, std::string_view name);
        /// @param address Local bind address.
        /// @param port Shared TCP/UDP port or zero for automatic assignment.
        /// @param name Callsign or server name.
        /// @param options Explicit access and publication settings.
        /// @return Whether a new room opened with the requested access policy.
        bool Host(std::string_view address, std::uint16_t port, std::string_view name, const Hosting& options);
        /// @param link Complete protected server destination.
        /// @param name Local callsign.
        /// @return Whether a pinned connection attempt started.
        bool Join(const Invitation& link, std::string_view name);
        /// @return Protected host's current sharing information, absent on LAN or on a guest.
        const std::optional<Invitation>& GetInvitation() const noexcept;
        /// @return Current access selection.
        Access GetAccess() const noexcept;
        /// @param slot Assigned guest route.
        /// @return Authenticated player key, visible only to the host.
        std::optional<net::Fingerprint> GetKey(std::uint8_t slot) const noexcept;
        /// @param slot Remote player to remove.
        /// @param participant Expected occupant, checked against reuse during menu navigation.
        /// @param ban Also deny future admissions by the same authenticated key.
        /// @return Whether this occupant was removed and any requested ban was saved.
        bool Remove(std::uint8_t slot, std::uint32_t participant, bool ban);
        /// @param key Authenticated installation key to restore.
        /// @return True if the host lifted the ban and saved the new list.
        bool Unban(const net::Fingerprint& key);
        /// @return Current server's blocked player keys.
        std::span<const BlockedPlayer> GetBans() const noexcept;
        /// Closes the transport and informs peers.
        ~Session();

        /// @copydoc API::Start
        bool Start(Role mode, std::string_view address, std::uint16_t port, std::string_view name) override;
        /// @copydoc API::Stop
        void Stop() noexcept override;
        /// @copydoc API::GetRoom
        Room GetRoom() const noexcept override;
        /// @return Current occupants to pin direct messages and commands to a draft.
        Audience GetAudience() const noexcept;

        /// @return Audible occupants, omitting the local player, dedicated seat and local mutes.
        Audience GetSpeakers() const noexcept;

        /// @param slot Seat in the current room.
        /// @return Whether this occupant is locally muted in chat and voice.
        bool IsMuted(std::uint8_t slot) const noexcept;
        /// @param slot Other player's seat.
        /// @param participant Incarnation shown when selecting the player.
        /// @param mute Locally suppress voice and text, without affecting other listeners.
        /// @return False after a departure or seat change.
        bool SetMuted(std::uint8_t slot, std::uint32_t participant, bool mute) noexcept;

        /// @param frame Local microphone data, with the encoder's playout serial.
        /// @return Whether at least one current peer was sent the packet.
        bool Speak(const protocol::Voice& frame);
        /// @param slot Non-local speaker.
        /// @return Next unread fragment from the current occupant only.
        std::optional<protocol::Voice> Listen(std::uint8_t slot) noexcept;

        /// @return Opt-in media for the admitted participants in this room.
        Sharing& GetSharing() noexcept
        {
            return sharing;
        }

        /// @return History for this connection only.
        const ChatLog& GetChat() const noexcept
        {
            return chat;
        }

        /// @param text Typed message or local slash command.
        /// @param audience Occupants captured when the draft was opened.
        /// @return How the entry should be completed.
        ChatResult Submit(std::string_view text, const Audience& audience);
        /// @copydoc API::Request
        bool Request(const Order& request) override;
        /// @param slot Occupied remote seat.
        /// @param grant Give or withdraw control on this connection.
        /// @return False if the seat or server type is invalid.
        bool SetOperator(std::uint8_t slot, bool grant) noexcept;
        /// @param slot Guest seat.
        /// @return Whether the current occupant holds an operator grant.
        bool IsOperator(std::uint8_t slot) const noexcept;
        /// @param status Mission choice and current native state.
        /// @param load Server's active attempt.
        void SetAdministration(Administration status, std::uint8_t load) noexcept;
        /// @return One request still valid on the current attempt and connection.
        std::optional<Order> TakeOrder() noexcept;
        /// Cancel pending remote actions after a change of mission or local console command.
        void InvalidateOrders() noexcept;
        /// @copydoc API::GetSampleAge
        std::uint64_t GetSampleAge(std::uint8_t slot) const noexcept override;
        /// @copydoc API::GetParticipant
        std::uint32_t GetParticipant(std::uint8_t slot) const noexcept override;
        /// @copydoc API::GetMember
        Member GetMember(std::uint8_t slot) const noexcept override;
        /// @copydoc API::SetHealth
        void SetHealth(std::uint8_t slot, float health) noexcept override;
        /// @copydoc API::AllowRevival
        void AllowRevival(std::uint8_t slot, std::uint8_t helper, bool checkpoint) noexcept override;
        /// @copydoc API::GetPlacement
        std::uint32_t GetPlacement(std::uint8_t slot) const noexcept override;
        /// @copydoc API::GetSample
        const Player* GetSample(std::uint8_t slot) const noexcept override;
        /// @copydoc API::GetPath
        const Path* GetPath(std::uint8_t slot) const noexcept override;
        /// @copydoc API::Publish
        bool Publish(std::uint32_t channel, Bytes data) noexcept override;
        /// @copydoc API::GetValue
        Bytes GetValue(std::uint32_t channel) const noexcept override;
        /// @copydoc API::Send
        bool Send(std::uint8_t slot, Stream stream, Bytes data) override;
        /// @copydoc API::Receive
        std::size_t Receive(std::uint8_t slot, Stream stream, protocol::Output output) noexcept override;

        /// @copydoc API::GetOffers
        std::span<const Offer> GetOffers() const noexcept override;

        /// @param time Monotonic milliseconds.
        /// @return Whether to capture local and mission poses for this frame.
        bool IsSampleDue(std::uint64_t time) const noexcept;

        /// Receives the latest remote actions before updating the campaign.
        /// @param time Monotonic milliseconds.
        /// @param sample Local campaign state at this tick.
        void BeginFrame(std::uint64_t time, const Player& sample);

        /// Publishes the current poses, receipts and events after the campaign has run.
        void EndFrame();

        /// @param pad Current local input, sent only by guests.
        void SetControls(const protocol::Controls& pad) noexcept;

        static constexpr std::uint64_t InputLifetime = 150; ///< Milliseconds before held input or an unresolved button expires.

        /// @param slot Admitted guest.
        /// @return Current accepted input on the server, null for stale or inhibited controls.
        const protocol::Controls* GetControls(std::uint8_t slot) const noexcept override;
        /// @param slot Receiving participant.
        /// @param record Server inventory without session metadata.
        /// @param checkpoint Keep a checkpoint for the next native retry.
        /// @return Whether the state was sent or already current.
        bool PublishEquipment(std::uint8_t slot, protocol::Equipment record, bool checkpoint = false);
        /// @param checkpoint Request the last saved equipment for a native retry.
        /// @return Owner-only loadout, absent before the initial issue.
        const protocol::Equipment* EquipmentForLoad(bool checkpoint = false) const noexcept;
        /// @param checkpoint BLACK is continuing after a checkpoint failure.
        /// @return The saved issue for a retry, or the personal live issue for an interrupted connection.
        const protocol::Equipment* EquipmentForSpawn(bool checkpoint) const noexcept;
        /// @return Owner-only correction after the last outstanding weapon request.
        const protocol::Equipment* EquipmentForPlay() const noexcept;
        /// @param weapon Zero-based definition held by the local guest.
        /// @return Whether the server has selected this weapon and released any previous weapon's recovery.
        bool CanPredictFire(unsigned weapon) const noexcept;

        /// @copydoc API::RequestItem
        bool RequestItem(protocol::ItemInput input) override;
        /// @copydoc API::TakeItem
        bool TakeItem(std::uint8_t slot, protocol::ItemInput& input) noexcept override;
        /// @copydoc API::RequestAction
        bool RequestAction(protocol::Action action, std::uint8_t weapon = 0) override;
        /// @copydoc API::TakeAction
        bool TakeAction(std::uint8_t slot, protocol::Action action, protocol::Controls* sampled = nullptr) noexcept override;

        /// @param slot Admitted guest.
        /// @return Whether the server still needs to choose a spawn point.
        bool NeedsSpawn(std::uint8_t slot) const noexcept;

        /// @param slot Admitted guest.
        /// @return Rescuer for a confirmed server recovery or Unassigned.
        std::uint8_t Rescuer(std::uint8_t slot) const noexcept;

        /// Place a server body and invalidate all inputs sampled before this move.
        /// @param slot Occupied guest seat.
        /// @param point Feet chosen by the simulation.
        /// @param yaw Heading in degrees.
        /// @return True after publishing a new placement.
        bool Deploy(std::uint8_t slot, const Vector& point, float yaw) noexcept;

        /// @return ID of the live network context or zero outside a campaign.
        foundry::Identifier GetContextID() const noexcept
        {
            return registration.GetContext().GetID();
        }

        /// @param slot Admitted seat.
        /// @return Direct connection serial for this admission, zero for a local or relayed seat.
        std::uint64_t GetConnectionID(std::uint8_t slot) const noexcept
        {
            return slot < Capacity && peers[slot].Link ? peers[slot].Link->GetID() : 0;
        }

        /// Publish the results of the server's physics and equipment simulation.
        /// @param slot Guest owned by the server.
        /// @param body Resolved character motion and view.
        void Resolve(std::uint8_t slot, const Player& body) noexcept;

        /// @return Current private server reply until TakeCorrection consumes it.
        const protocol::Feedback* GetFeedback() const noexcept;
        /// @return The newest command-relative correction, or no value on a host.
        std::optional<Correction> TakeCorrection() noexcept;
        /// @param step Correction actually applied by the local controller.
        void Corrected(const Correction& step) noexcept;

    private:
        friend class Sharing;
        static constexpr unsigned Stale = 2000; ///< Hide old pose and mod data before transport timeout.

        /// Six commands cover the accepted 150 ms input window at 30 Hz.
        struct LookSample
        {
            std::uint64_t Received = 0;  ///< Server receipt time.
            std::uint32_t Serial = 0;    ///< Serial shared across both transports.
            protocol::Controls Pad = {}; ///< Validated controls only.
        };

        /// At most one unconsumed edge per control. Bursts cannot build up a backlog.
        struct Edge
        {
            std::uint64_t Received = 0; ///< Arrival on the server's monotonic clock.
            std::uint32_t Serial = 0;   ///< Last control before this edge supplies aim.
            protocol::Press Input = {}; ///< Invalid sentinel until a button is pressed.
        };

        /// The ordered channel can deliver a cancellation and replacement in the same tick.
        struct ItemQueue
        {
            /// Receipt times use only the host's monotonic clock.
            struct Entry
            {
                protocol::ItemInput Input; ///< Validated message.
                std::uint64_t Time = 0;    ///< Time of admission.
            };

            std::array<Entry, 8> Entries = {}; ///< Bounded per-peer work and memory.
            std::size_t First = 0;             ///< Next message to consume.
            std::size_t Count = 0;             ///< Unconsumed messages.
            std::uint32_t Serial = 0;          ///< Last accepted packet.
            bool Received = false;             ///< A serial of zero is valid after wrap.
        };

        /// One occupied room slot.
        struct Participant
        {
            VoiceInbox Voice;                                                              ///< Unread packets and relay budget for this speaker.
            ChatBudget Budget;                                                             ///< Per-sender chat limit, reset on a new connection.
            std::optional<std::uint32_t> LastLine;                                         ///< Last accepted reliable chat sequence.
            Member Record;                                                                 ///< Server-selected gameplay identity, separate from connection privileges.
            std::optional<net::Connection> Link;                                           ///< Only for a direct connection.
            std::uint64_t Window = 0;                                                      ///< Packet accounting interval.
            unsigned Frames = 0;                                                           ///< Accepted packets in this interval.
            std::uint32_t ID = 0;                                                          ///< Zero for a free slot.
            std::uint32_t Serial = 0;                                                      ///< Most recent player state.
            std::uint64_t Heard = 0;                                                       ///< Last accepted traffic.
            std::uint64_t Sampled = 0;                                                     ///< Arrival of last pose.
            Path Steps = {};                                                               ///< Positions still available to consumers.
            Player Pose = {};                                                              ///< Latest participant sample.
            std::array<LookSample, 6> Look = {};                                           ///< Bounded look history for out-of-order UDP and TCP arrivals.
            std::uint8_t Count = 0;                                                        ///< Number of valid look samples.
            std::uint8_t Cursor = 0;                                                       ///< Next slot to write.
            std::array<Edge, static_cast<unsigned>(protocol::Action::Count)> Buttons = {}; ///< Edges accepted for this body.
            ItemQueue Interactions;                                                        ///< Guest commands awaiting host simulation.
            protocol::Equipment Equipment;                                                 ///< Latest live state, private to its owner.
            protocol::Equipment Saved;                                                     ///< Last recorded checkpoint, never a different occupant's kit.
            std::uint32_t LastPress = 0;                                                   ///< Reliable input serial, independent of UDP controls.
            bool Pressed = false;                                                          ///< Includes a valid serial of zero after wrap.
            protocol::Input Command = {};                                                  ///< Latest accepted pad intent.
            std::uint32_t Placement = 0;                                                   ///< Serial of the last server relocation.
            float Health = 0;                                                              ///< Server health at the current placement.
            bool Checkpoint = false;                                                       ///< Cause of this revival or one about to be committed.
            std::uint32_t Helper = 0;                                                      ///< Approved rescuer's participant identity.
            std::uint8_t Rescue = Unassigned;                                              ///< Approved rescuer's seat.
            bool ReadyToSpawn = false;                                                     ///< Observed the current mission baseline.
            bool PoseChanged = false;                                                      ///< Unpublished player sample accepted by the server.
            bool ArmsChanged = false;                                                      ///< Unpublished animation sample accepted by the server.
            bool Sample = false;                                                           ///< A state has arrived.
            bool Operator = false;                                                         ///< Console grant scoped to this incarnation.
            bool Notify = false;                                                           ///< This seat needs updated controls.
            std::uint32_t Revision = 1;                                                    ///< Reject actions issued before changes of authority.
            std::uint32_t LastOrder = 0;                                                   ///< Sequence of the last accepted request.
            std::optional<Order> Request;                                                  ///< One pending decision, erased on revocation or disconnect.
        };

        /// Small host-authoritative replication channel.
        struct Value
        {
            std::uint32_t ID = 0;                                   ///< Mod-defined channel.
            std::uint32_t Serial = 0;                               ///< Last accepted update.
            SeatMask Pending = 0;                                   ///< Recipients still awaiting reliable delivery.
            std::size_t Size = 0;                                   ///< Bytes of active data.
            std::array<std::uint8_t, protocol::MaxValue> Data = {}; ///< Payload owned by the room.
        };

        /// Host identity is shared by replies from different network interfaces.
        struct Advertisement
        {
            std::uint32_t ID = 0;   ///< Hosting incarnation.
            std::uint64_t Seen = 0; ///< Last reply on the selected interface.
        };

        /// Only active network seats can carry permissions. History carries none.
        struct Resident
        {
            protocol::ResumeKey Key = {};             ///< Private continuity label.
            std::uint32_t ID = 0;                     ///< First admission, not a transport route.
            std::uint64_t Last = 0;                   ///< Last disconnect on the simulation clock.
            bool Present = false;                     ///< Never recycle a live entry.
            std::optional<net::Fingerprint> Identity; ///< Protected reconnects require the same installation key.
        };

        /// One dual-protocol connection awaiting a bounded compatibility exchange.
        struct Candidate
        {
            std::optional<net::Connection> Peer; ///< Empty for a free entry.
            std::uint64_t Deadline = 0;          ///< Never refreshed by malformed messages.
            bool Answered = false;               ///< Installation list already received.
            bool Compatible = false;             ///< Passed the full comparison.
        };

        /// @param mode Requested role.
        /// @param address Numeric interface or server.
        /// @param port Service port.
        /// @param name Callsign or room name.
        /// @param dedicated Omit the local host player.
        /// @param security Complete address and credential policy.
        /// @return Whether discovery or transport startup succeeded.
        bool Open(Role mode, std::string_view address, std::uint16_t port, std::string_view name, bool dedicated, net::NetworkSecurity security);
        /// @return Whether the locally owned identity is available.
        bool Identify();
        /// @return Whether a protected listener can enforce the current ban list.
        bool ReadBans();
        /// @param proposed Validated replacement list.
        /// @return True after committing the entire change.
        bool SaveBans(std::vector<BlockedPlayer> proposed);
        /// @param peer Peer excluded from all campaign routes.
        /// @param reason Private terminal decision.
        void Deny(const net::Connection& peer, JoinError reason);
        /// @param event Logical TCP and UDP peer change.
        void ConnectionChanged(const net::ConnectionEvent& event);
        /// @param other Remote installation.
        /// @param peer Transport source.
        void Check(const protocol::Compatibility& other, const net::Connection& peer);
        /// @param request Continuity label of a compatible peer.
        /// @param peer Physical connection used for both admission messages.
        void Admit(const protocol::Enter& request, const net::Connection& peer);
        /// @param key Previously issued continuity label, empty on first join.
        /// @param occupant Fresh connection ID.
        /// @param identity Authenticated key for a protected connection.
        /// @return Record for this player or an empty handle when already connected.
        Member Enroll(const protocol::ResumeKey& key, std::uint32_t occupant, const std::optional<net::Fingerprint>& identity);
        /// @param assignment New server-issued identity.
        /// @param peer Transport source.
        void Assign(const protocol::Assignment& assignment, const net::Connection& peer);
        /// Installs handlers scoped to this registration.
        /// @return False when a listener failed to register.
        bool Subscribe();
        /// Drives discovery, candidate expiry and retry deadlines.
        void UpdateAdmission();
        /// Publishes roster metadata after changes.
        void UpdateContext();
        /// @param from Physical sender.
        /// @param listing Validated LAN reply.
        void RecordOffer(const net::Endpoint& from, const protocol::Listing& listing);
        /// @param index Participant whose lifetime ended.
        void Clear(std::uint8_t index) noexcept;
        /// Forgets peer identities and snapshots.
        void Reset() noexcept;
        /// @param index Destination slot.
        /// @param type Wire message.
        /// @param size Prepared payload length.
        /// @return Whether the chosen transport accepted the frame.
        bool Transmit(std::uint8_t index, protocol::Kind type, std::size_t size);
        /// Publishes accepted peer poses once per tick, without forwarding their private receipts.
        void ReplicatePeers();

        /// @param slot Admitted sender.
        /// @param serial Ordered input serial.
        /// @param press Syntactically valid input edge.
        void AcceptPress(std::uint8_t slot, std::uint32_t serial, const protocol::Press& press) noexcept;
        /// @param slot Admitted sender.
        /// @param serial Ordered input serial.
        /// @param input Inventory interaction on the current body.
        void AcceptItem(std::uint8_t slot, std::uint32_t serial, const protocol::ItemInput& input) noexcept;
        /// @param slot Recipient of the simulation result.
        void SendFeedback(std::uint8_t slot);
        /// Sample the input and receipts for route zero.
        void SendControls();
        /// @param slot Admitted guest.
        /// @param serial Monotonic packet sequence.
        /// @param input Structurally validated input.
        void AcceptControls(std::uint8_t slot, std::uint32_t serial, const protocol::Input& input) noexcept;
        /// @param serial Monotonic server sequence.
        /// @param update Authoritative state of the guest's controller.
        void Correct(std::uint32_t serial, const protocol::Feedback& update) noexcept;
        /// @param sample Current local mission sample.
        void ResetAttempt(const Player& sample) noexcept;
        /// @param from Physical connection.
        /// @param header Validated campaign route.
        /// @param body Typed packet contents.
        void Dispatch(const net::Connection& from, const protocol::Header& header, Bytes body);
        /// @param source Server-validated sender.
        /// @param serial Voice playout counter, unaffected by other frame types.
        /// @param body Validated mono frame or release marker.
        /// @return Whether the packet was queued to any other player.
        bool ForwardVoice(std::uint8_t source, std::uint32_t serial, Bytes body);
        /// @param header Route authorized for this recipient.
        /// @param body Packet body validated by its decoder.
        void Apply(const protocol::Header& header, Bytes body);
        /// @param header Validated host control header.
        /// @param body Validated roster or host channel.
        void Control(const protocol::Header& header, Bytes body);
        /// @param slot Reliable recipient.
        /// @return Whether this recipient has been sent the latest occupant IDs.
        bool FlushRoster(std::uint8_t slot);
        /// Queue due gameplay packets before flushing optional media.
        void SendSample();
        /// @param slot Confirmed logical destination.
        void Flush(std::uint8_t slot);
        /// @param channel Application identifier.
        /// @return Reserved slot or null for a non-campaign channel.
        Value* Find(std::uint32_t channel) noexcept;

        std::array<Offer, 32> offers = {};                ///< Deduplicated LAN responses.
        std::array<Advertisement, 32> sources = {};       ///< Discovery metadata in offer order.
        std::size_t offerCount = 0;                       ///< Occupied entries.
        net::NetworkContextRegistry& registry;            ///< Owned by the runtime.
        const foundry::ModIdentity& owner;                ///< Loader identity.
        std::filesystem::path banPath;                    ///< Private list outside game saves and package files.
        std::optional<net::NetworkIdentity> credential;   ///< Reused across sessions on this installation.
        std::optional<Invitation> invitation;             ///< Host only, expires with this room.
        std::vector<BlockedPlayer> bans;                  ///< Enforced before the server describes its installation.
        Access access = Access::LAN;                      ///< Remains unchanged until the connection is closed.
        net::NetworkRegistration registration;            ///< Lifetime of the current campaign context.
        std::vector<net::Subscription> subscriptions;     ///< Removed before closing the context.
        std::unique_ptr<net::ServerBrowser> browser;      ///< Present only while searching.
        net::Endpoint server;                             ///< Server to contact or discover.
        protocol::Compatibility installation;             ///< Validated at both endpoints.
        std::array<Resident, Member::Limit> history = {}; ///< Private room records.
        protocol::ResumeKey resume = {};                  ///< Guest label held across automatic reconnect only.
        std::array<Candidate, 16> pending = {};           ///< Includes rejected connections waiting for shutdown.
        std::string mismatch;                             ///< First package that differs.
        std::uint64_t attempted = 0;                      ///< Start of admission retries.
        std::uint64_t retry = 0;                          ///< Earliest permitted reconnect.
        bool matched = false;                             ///< Local compatibility check completed.
        bool contextDirty = false;                        ///< Refresh metadata outside network callbacks.
        std::uint32_t nextParticipant = 0;                ///< Per-room occupant ID allocator.
        /// @param slot Admitted guest.
        void SendAdministration(std::uint8_t slot);
        /// @param header Verified participant route.
        /// @param body Validated authority or order payload.
        void Manage(const protocol::Header& header, Bytes body) noexcept;

        /// @param header Authenticated sender and serial.
        /// @param body Reliable submission or server relay.
        void ReceiveChat(const protocol::Header& header, Bytes body);
        /// @param message Authored message with a verified source participant.
        /// @return Whether the intended delivery was accepted.
        bool Relay(const protocol::Chat& message);
        /// @param message Verified line intended for the local player.
        void Display(const protocol::Chat& message);
        /// @param slot Current participant to identify in a transcript.
        /// @return Local, bounded display label including the command seat.
        std::string Label(std::uint8_t slot) const;
        /// @param input Slash command line without the leading slash.
        /// @param audience Occupants captured at the start of editing.
        /// @return Local outcome. No received chat line ever enters the command parser.
        ChatResult Command(std::string_view input, const Audience& audience);
        /// @param text Validated user text.
        /// @param target Intended destination, empty for the whole room.
        /// @return Delivery status for the editor.
        ChatResult Say(std::string_view text, protocol::Addressee target);

        Sharing sharing = Sharing(*this);             ///< Screen media and per-receiver subscriptions.
        ChatLog chat;                                 ///< Messages visible on this machine.
        Room room;                                    ///< Local role and presence mask.
        std::uint8_t adminLoad = 0;                   ///< Invalidate orders on every retry, even on the same level.
        std::uint32_t incarnation = 0;                ///< Local session ID.
        std::uint32_t sequence = 0;                   ///< Outgoing packet serial.
        std::uint32_t rosterSerial = 0;               ///< Latest membership revision.
        std::uint32_t transfer = 0;                   ///< Next baseline ID.
        std::uint64_t now = 0;                        ///< Current tick.
        std::uint64_t nextSend = 0;                   ///< Next state deadline in milliseconds times SampleRate.
        std::uint64_t nextControl = 0;                ///< Roster or handshake deadline.
        std::array<char, 64> nickname = {};           ///< Local nickname.
        std::array<Participant, Capacity> peers = {}; ///< Indexed by room slot.
        std::optional<protocol::Feedback> feedback;   ///< Latest unconsumed reply for the guest.
        Prediction prediction;                        ///< Guest-only reconciliation history.
        protocol::Controls controls = {};             ///< Local intent sampled on the title thread.
        std::uint32_t attempt = 0;                    ///< Authority identity across mission restarts.
        std::uint32_t feedbackSerial = 0;             ///< Last server correction header.
        bool receivedFeedback = false;                ///< Sequence initialized on this connection.
        bool sentName = false;                        ///< TCP accepted our nickname.
        std::array<Replication, Capacity> traffic;    ///< Per-destination receipts and queues.
        std::array<Value, 7> values = {};             ///< Two resident script histories and five campaign controls.
        SeatMask rosterPending = 0;                   ///< Send on admission, departure and backpressure only.
        protocol::Buffer outgoing;                    ///< Scratch packet reused for each send.
    };
}
