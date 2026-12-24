// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#ifndef JASPERENGINE_NETWORKPEER_H
#define JASPERENGINE_NETWORKPEER_H

namespace jasperengine::netlua {

// An optional wire protocol. Plain NetworkSocket never interprets game bytes.
// Kept in Lua so that the exact packet layout, timers and ordering rules are the
// same in native and browser players. See docs/mcp/guide/networking.md.
inline constexpr char peerSource[] = R"lua(
local format = ">c2BBI2I4I4"
local headerSize = string.packsize(format)
local snapshot, ordered, ack, ping, pong = 0, 1, 2, 3, 4
local mask, half = 0xffffffff, 0x80000000

local function packet(kind, ch, seq, bytes)
    return string.pack(format, "JP", 1, kind, ch, seq, #bytes) .. bytes
end

local function number(options, key, default, lo, hi, integer)
    local n = options[key]
    if n == nil then return default end
    assert(type(n) == "number" and n >= lo and n <= hi and (not integer or math.type(n) == "integer"),
           "invalid peer option " .. key)
    return n
end

local function create(socket, options)
    assert(not socket:isDone() and socket.state ~= "closing", "the socket is closing or closed")
    assert(not socket.onMessage and not socket.onUpdate, "use a dedicated socket without onMessage or onUpdate")
    if options == nil then options = {} end
    assert(type(options) == "table", "expected a peer options table")
    local peer = {socket = socket}
    local interval = number(options, "pingInterval", 1, 0, 86400)
    local timeout = number(options, "pingTimeout", 5, 0.001, 86400)
    local delay = number(options, "resendDelay", 0.15, 0.001, 86400)
    local maxDelay = number(options, "resendMaxDelay", math.max(delay, 2), delay, 86400)
    local retries = number(options, "maxRetries", 10, 0, 65535, true)
    local window = number(options, "windowSize", 256, 1, 65536, true)
    local maxBytes = number(options, "maxPendingBytes", 4194304, 1, 1 << 30, true)
    local maxSize = number(options, "maxMessageSize", 1048576, 1, 1 << 30, true)
    local maxChannels = number(options, "maxChannels", 256, 1, 65536, true)
    local callbacks = {onOpen=true, onClose=true, onReconnect=true, onError=true, onMessage=true,
                       onPong=true, onUpdate=true, encode=true, decode=true}
    local limits = {pingInterval=true, pingTimeout=true, resendDelay=true, resendMaxDelay=true,
                    maxRetries=true, windowSize=true, maxPendingBytes=true, maxMessageSize=true, maxChannels=true}
    for key, value in pairs(options) do
        if callbacks[key] then
            assert(type(value) == "function", "expected a function for peer option " .. key)
            peer[key] = value
        else
            assert(limits[key], "unknown peer option " .. tostring(key))
        end
    end

    local stats = {sent=0, received=0, retransmissions=0, duplicates=0, unreliableLost=0,
                   pongs=0, lostPings=0, roundTripTime=-1, jitter=0, pending=0, pendingBytes=0}
    local channels, numChannels, pending, probes, probeSeq, probeCount, lastProbe
    local datagrams, stream, header, parts, needed, frame, waiting, waitingBytes, closing
    local function reset()
        channels, numChannels, pending, probes, probeCount = {}, 0, {}, {}, 0
        stats.pending, stats.pendingBytes, waiting, waitingBytes = 0, 0, 0, 0
        lastProbe, probeSeq = Network.time(), 0
        header, parts, frame, needed, closing = "", {}, nil, 0, false
        datagrams = socket.transport == "udp" or socket.maxDatagramSize > 0
        stream = socket.transport == "tcp" or (socket.transport == "webtransport" and not datagrams)
    end
    reset()

    local function fail(code, message)
        socket:abort()
        if peer.onError then peer.onError(code, message, peer) else error(code .. " " .. message, 0) end
    end

    local function state(ch)
        if channels[ch] then return channels[ch] end
        if numChannels >= maxChannels then return nil end
        local c = {[snapshot]=0, [ordered]=0, want=1, oldest=1, latest=0, queue={}}
        channels[ch], numChannels = c, numChannels + 1
        return c
    end

    local function sample(rtt)
        if stats.roundTripTime >= 0 then
            stats.jitter = stats.jitter + (math.abs(rtt - stats.roundTripTime) - stats.jitter) / 16
        end
        stats.roundTripTime = rtt
    end

    function peer:getStats()
        local result = {}
        for k, v in pairs(stats) do result[k] = v end
        result.packetLoss = stats.lostPings / math.max(1, stats.pongs + stats.lostPings)
        return result
    end

    function peer:close(code, reason)
        local ok, err = socket:close(code, reason)
        if not ok then return false, err end
        closing = true
        return true
    end

    function peer:ping()
        if probeCount >= window then return false, "backpressure" end
        local seq = (probeSeq + 1) & mask
        local ok, err = socket:sendBinary(packet(ping, 0, seq, ""))
        if not ok then return false, err end
        lastProbe = Network.time()
        probeSeq, probes[seq], probeCount = seq, lastProbe, probeCount + 1
        return true, seq
    end

    function peer:send(ch, data, reliable)
        assert(math.type(ch) == "integer" and ch >= 0 and ch <= 65535, "channel must be in 0..65535")
        if reliable == nil then reliable = true end
        assert(type(reliable) == "boolean", "expected a boolean for reliable")
        if not socket:isOpen() then return false, "not_open" end
        local bytes = data
        if self.encode then bytes = self.encode(data, ch, reliable) end
        assert(type(bytes) == "string", "expected bytes or an encode function returning bytes")
        if #bytes > maxSize or (datagrams and #bytes + headerSize > socket.maxDatagramSize) then
            return false, "too_large"
        end
        local track = reliable and datagrams
        if track and (stats.pending >= window or stats.pendingBytes + headerSize + #bytes > maxBytes) then
            return false, "backpressure"
        end
        local c = state(ch)
        if not c then return false, "channel_limit" end
        local kind = reliable and ordered or snapshot
        local seq = (c[kind] + 1) & mask
        -- Later packets may already be acknowledged while the first is missing.
        -- Stay within the receiver's reorder window until that gap closes.
        if track and ((seq - c.oldest) & mask) >= window then return false, "backpressure" end
        local message = packet(kind, ch, seq, bytes)
        local ok, err = socket:sendBinary(message)
        if not ok then return false, err end
        c[kind], stats.sent = seq, stats.sent + 1
        if track then
            local wait = math.min(maxDelay, math.max(delay, stats.roundTripTime + 4 * stats.jitter))
            pending[(ch << 32) | seq] = {data=message, time=Network.time(), wait=wait, retries=0}
            stats.pending, stats.pendingBytes = stats.pending + 1, stats.pendingBytes + #message
        end
        return true, seq
    end

    local function deliver(ch, bytes, reliable, seq)
        stats.received = stats.received + 1
        local data = bytes
        if peer.decode then
            local ok, value = pcall(peer.decode, bytes, ch, reliable)
            if not ok then return fail("decode", tostring(value)) end
            data = value
        end
        if peer.onMessage then
            local ok, err = pcall(peer.onMessage, ch, data, reliable, peer, seq)
            if not ok then return fail("callback", tostring(err)) end
        end
    end

    local function receive(kind, ch, seq, bytes)
        if kind == ping then
            socket:sendBinary(packet(pong, 0, seq, ""))
        elseif kind == pong then
            if probes[seq] then
                local rtt = Network.time() - probes[seq]
                probes[seq], probeCount, stats.pongs = nil, probeCount - 1, stats.pongs + 1
                sample(rtt)
                if peer.onPong then
                    local ok, err = pcall(peer.onPong, rtt, peer)
                    if not ok then return fail("callback", tostring(err)) end
                end
            end
        elseif kind == ack then
            local key = (ch << 32) | seq
            local item = pending[key]
            if item then
                pending[key] = nil
                stats.pending, stats.pendingBytes = stats.pending - 1, stats.pendingBytes - #item.data
                local c = channels[ch]
                local nextSeq = (c[ordered] + 1) & mask
                while c.oldest ~= nextSeq and not pending[(ch << 32) | c.oldest] do
                    c.oldest = (c.oldest + 1) & mask
                end
                if item.retries == 0 then sample(Network.time() - item.time) end
            end
        else
            local c = state(ch)
            if not c then return fail("channel_limit", "too many channels") end
            if kind == snapshot then
                local distance = (seq - c.latest) & mask
                if distance == 0 or distance >= half then
                    stats.duplicates = stats.duplicates + 1
                    return
                end
                stats.unreliableLost = stats.unreliableLost + distance - 1
                c.latest = seq
                return deliver(ch, bytes, false, seq)
            end
            local distance = (seq - c.want) & mask
            if distance >= half or c.queue[seq] then
                stats.duplicates = stats.duplicates + 1
            elseif distance == 0 then
                c.want = (seq + 1) & mask
                if datagrams then socket:sendBinary(packet(ack, ch, seq, "")) end
                deliver(ch, bytes, true, seq)
                while socket:isOpen() and c.queue[c.want] do
                    local n, nextBytes = c.want, c.queue[c.want]
                    c.want, c.queue[n] = (n + 1) & mask, nil
                    waiting, waitingBytes = waiting - 1, waitingBytes - #nextBytes
                    deliver(ch, nextBytes, true, n)
                end
                return
            elseif not datagrams then
                return fail("protocol", "out-of-order packet on a reliable transport")
            elseif distance < window and waiting < window and waitingBytes + #bytes <= maxBytes then
                c.queue[seq] = bytes
                waiting, waitingBytes = waiting + 1, waitingBytes + #bytes
            else
                return -- no ACK until there is room in the reorder buffer
            end
            if datagrams then socket:sendBinary(packet(ack, ch, seq, "")) end
        end
    end

    -- TCP and bidirectional WebTransport streams can split even the length
    -- field. Datagram and WebSocket boundaries are checked before dispatch.
    local function read(bytes)
        local i = 1
        if not stream and #bytes < headerSize then return fail("protocol", "truncated peer packet") end
        while i <= #bytes and socket:isOpen() do
            if not frame then
                local n = math.min(headerSize - #header, #bytes - i + 1)
                header, i = header .. bytes:sub(i, i + n - 1), i + n
                if #header < headerSize then return end
                local magic, version, kind, ch, seq, size = string.unpack(format, header)
                if magic ~= "JP" or version ~= 1 or kind > pong or (kind >= ack and size ~= 0)
                   or (kind >= ping and ch ~= 0) or size > maxSize or (not stream and size ~= #bytes - i + 1) then
                    return fail("protocol", "invalid peer packet header or length")
                end
                header, frame, needed = "", {kind, ch, seq}, size
            end
            local n = math.min(needed, #bytes - i + 1)
            local chunk = bytes:sub(i, i + n - 1)
            needed, i = needed - n, i + n
            if needed == 0 then
                parts[#parts + 1] = chunk
                local f, payload = frame, table.concat(parts)
                frame, parts = nil, {}
                receive(f[1], f[2], f[3], payload)
            elseif n > 0 then
                -- Bound the number of fragments without repeatedly copying a long prefix.
                while #parts > 0 and #parts[#parts] <= #chunk do
                    chunk = table.remove(parts) .. chunk
                end
                parts[#parts + 1] = chunk
            end
        end
    end

    local function update(now)
        for key, item in pairs(pending) do
            if now - item.time >= item.wait then
                if item.retries >= retries then return fail("delivery_timeout", "reliable packet went unacknowledged") end
                local ok, err = socket:sendBinary(item.data)
                if ok then
                    item.wait, item.time = math.min(maxDelay, item.wait * 2), now
                    item.retries, stats.retransmissions = item.retries + 1, stats.retransmissions + 1
                elseif err ~= "backpressure" then return fail(err, "could not retransmit") end
            end
        end
        for seq, sent in pairs(probes) do
            if now - sent >= timeout then
                probes[seq], probeCount, stats.lostPings = nil, probeCount - 1, stats.lostPings + 1
            end
        end
        if interval > 0 and now - lastProbe >= interval then peer:ping() end
        if peer.onUpdate then peer.onUpdate(now, peer) end
    end

    local open, close, reconnect, failure = socket.onOpen, socket.onClose, socket.onReconnect, socket.onError
    socket.onOpen = function(s)
        reset()
        if open then open(s) end
        if peer.onOpen then peer.onOpen(peer) end
    end
    socket.onClose = function(code, reason, clean, s)
        local truncated = clean and stream and not closing and (#header > 0 or frame ~= nil)
        reset()
        if close then close(code, reason, clean, s) end
        if truncated then
            code, reason, clean = 1002, "stream ended inside a peer packet", false
            if peer.onError then peer.onError("protocol", reason, peer) end
        end
        if peer.onClose then peer.onClose(code, reason, clean, peer) end
    end
    socket.onReconnect = function(attempt, seconds, s)
        reset()
        if reconnect then reconnect(attempt, seconds, s) end
        if peer.onReconnect then peer.onReconnect(attempt, seconds, peer) end
    end
    socket.onError = function(code, reason, s)
        if failure then failure(code, reason, s) end
        if peer.onError then peer.onError(code, reason, peer) end
    end
    socket.onMessage, socket.onUpdate = read, update
    return peer
end

return create
)lua";
}

#endif
