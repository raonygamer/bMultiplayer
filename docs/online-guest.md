# Online guest adapter

This code covers the v3.0.2 directory, seat exchange and title handshake. It has no EOS dependency. There is no live provider or public browser in this build. Native invitations and public server links still connect directly to bMultiplayer servers.

## Provider contract

Use one [Guest](../include/multiplayer/session/compat/Guest.hpp) per online client. Keep it on one thread across join attempts. The provider owns authentication, lobby membership, owner identity, socket permissions and leaving the service. The adapter never receives account credentials.

1. Search the [Listing](../include/multiplayer/protocol/compat/Listing.hpp) bucket. For a private invite, use `Listing::Lookup` on the six-character code and search by the full ID. Pass the provider metadata and borrowed string attributes to `Listing::Find`. Supply the code only for an exact lookup.
2. Call `Begin` with the selected row, provider handle and guest identity. Capture the returned generation in the join request and its callbacks. Discard a zero result. On a successful join, pass the member snapshot and the local provider member ID to `Confirm`. Repeat on membership changes. A full lobby is valid after joining.
3. Poll on the same thread using monotonic milliseconds. Send each message in the returned batch separately on its specified socket and channel with unreliable, unordered delivery. Consume or copy the views before another adapter call. Channel 1 carries seat requests. Channel 0 carries framed title messages.
4. Feed `Receive` the generation, sender, socket and channel from the provider callback. Never take those values from the sender's payload or substitute the current generation for a queued callback. Only a confirmed owner may assign a seat.
5. Use `GetTitle` for the selection. `Stage::Starting` acknowledges the locked campaign page and continues to retry. A lobby claim alone cannot start the native campaign.
6. On disconnect call `Leave` for the captured generation and leave the provider lobby. On owner change the old route is retired. A new join needs freshly verified metadata. The guest never promotes itself to host.

The provider still needs an authorized client on the same deployment to reach live rooms. Neither the protocol fingerprint nor a lobby code grants service access. This adapter does not admit foreign traffic to a native server.

## Local checks

Run `brunner-tests --filter campaign-online` to exercise the synthetic directory, owner, packet loss, slot reassignment, stale generations, exact message bytes and fragment reassembly. These checks run offline.
