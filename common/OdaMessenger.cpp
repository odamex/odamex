// Emacs style mode select   -*- C++ -*-
//-----------------------------------------------------------------------------
//
// Copyright (C) 2026 by Jim Thoenen.
//
// This program is free software; you can redistribute it and/or
// modify it under the terms of the GNU General Public License
// as published by the Free Software Foundation; either version 2
// of the License, or (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// DESCRIPTION:
//  The Odamex messenger; packet assembly, reliability protocol, queueing
//
//-----------------------------------------------------------------------------sx
#include "OdaMessenger.h"

#include "i_net.h"
#include "msg_message.h"
#include "msg_pack.h"

EXTERN_CVAR (log_packetdebug)

//  -------------- Receiving functions --------------

MessageResultEnum OdaMessenger::Receive(buf_t& io_rawBuf)
{
	const PacketHeaderType header {io_rawBuf};

	m_immediateReceiveBuffer.clear();

	if (m_sender.GetMode() == SequenceSender::CRITICAL_FAILURE or m_senderHigh.GetMode() == SequenceSender::CRITICAL_FAILURE)
	{
		return MessageResultEnum::ABORT;
	}

	// If somehow we've overflowed on header decode, just shrug, discard, and move on.
	if (io_rawBuf.overflowed)
	{
		return MessageResultEnum::ABORT;
	}

	if (header.flags & PacketHeaderType::FLAG_UNUSED_MASK)
	{
		PrintFmt(PRINT_WARNING, "Protocol flag bits ({}) were not understood\n", header.flags);
		return MessageResultEnum::ABORT;
	}

	if (m_isBitBucket)
	{
		return MessageResultEnum::DEFER;
	}

	if (header.flags & PacketHeaderType::FLAG_COMPRESSED)
	{
		m_packet.GetCompressorRef().Decompress(io_rawBuf);
	}

	const size_t fullSize               = io_rawBuf.size();
	const size_t startOfReliableData    = io_rawBuf.TellRead();

	// Do some sanity checking.
	//
	// No need to check startOfReliableData because that and fullSize are direct results of packet reception
	// and header read.  Once we start looking at the values in the header, then we take a closer look.
	//
	// Can't look beyond the end of the message.  Discard and move on if it's that bad.
	if (fullSize < startOfReliableData + header.reliableSize)   // note: reliableSize is unsigned
	{
		return MessageResultEnum::ABORT;
	}

	if (header.reliableSize)
	{
		const bool isHighPriority = header.flags & PacketHeaderType::FLAG_HIGH_PRIORITY;
		SequenceReceiver& receiverRef = isHighPriority ? m_receiverHigh : m_receiver;

		if (not receiverRef.RegisterReliablePacket(header, header.reliableSize, io_rawBuf))
		{
			// Was it a worthless / duplicate retransmit?  Skip over the content.
			io_rawBuf.SeekRead(header.reliableSize, buf_t::BT_CURRENT);
		}

		// Send an ACK to the originating messenger.
		if (not simulated_connection)
		{
			buf_t& ack = m_outgoingHighBestEffortQueue.Obtain();
			ack.WriteUnVarint(isHighPriority ? msg_ack_high : msg_ack);
			ack.WriteLong(header.sequence);
		}
	}

	const size_t bestEffortSize = io_rawBuf.BytesLeftToRead();

	if (bestEffortSize > 0)
	{
		if (bestEffortSize > m_immediateReceiveBuffer.maxsize())
		{
			m_immediateReceiveBuffer.resize(bestEffortSize + 1);    // +1 because that's what buf_t needs...
		}

		// IMPORTANT NOTE:  The best-effort packet queuing and deferred reception is a part of a future
		//                  broader mobj rollback reconciliation feature.  We disable it for now because
		//                  if we don't have mobj rollback enabled, then it can cause updates that should
		//                  be handled in a timely manner to be deferred if network latency jitter or packet
		//                  loss is prevalent, causing a visible backwards stutter on missiles and other
		//                  things.
		//
		//                  Do not enable the following until holistic rollback is implemented.

#ifdef ODAMESSENGER_ENABLE_BE_PACKET_QUEUE

		// One subtlety: Best effort / normal-priority messages that are "too old" are still handled
		//               because they could still have data mobjs that's more current than the mobjs'
		//               last reliable update, which could be even older.
		//
		// Another subtlety: the header sequence will be -1 for any best-effort-only packets that predate
		//                   any reliable messages.  Therefore we can't consider the sequence to be "old"
		//                   unless it has a value >= 0.
		//
		// Another one: When a best-effort payload and reliable payload are delivered together, the BE
		//              portion is considered "too new" which means it gets placed in the BE queue of
		//              the same table entry that the reliable portion goes into.  After we handle the
		//              reliable portion, subsequent BE-only packets are handled via the immediate buffer.

		// TODO:  Perhaps header.seque should be checked against receiver.CurrentSequence instead of the
		//        current received packet sequence number, because the latter can be misordered in some
		//        situations.

		const bool isHighPriority   = (header.flags & PacketHeaderType::FLAG_HIGH_PRIORITY) != 0;
		const bool isNormalPriority = not isHighPriority;
		const bool isHighTooOld     = isHighPriority   and header.sequence >= 0 and header.sequence < GetCurrentReceivedPacketSequenceNumber();
		const bool isNormalTooNew   = isNormalPriority and header.sequence > GetCurrentReceivedPacketSequenceNumber();

		// No matter what, we want to handle any acks and ping requests that are in the packet
		// immediately, regardless of whether they're older or newer than expected.  These are
		// critical to keeping retransmissions under control under rough network conditions.
		// We do this by copying these messages into the immediate receive buffer so that they
		// get evaluated very shortly after we return from this function, assuming
		// NextReceivedPacket() is called shortly thereafter.

		if (isHighTooOld or isNormalTooNew)
		{
			const size_t startOfBestEffort = io_rawBuf.TellRead();
			while (io_rawBuf.BytesLeftToRead())
			{
				const auto msgFormatID = msg_t(io_rawBuf.ReadUnVarint());
				switch (msgFormatID)
				{
					case msg_ack:
						m_immediateReceiveBuffer.WriteUnVarint(msgFormatID);
						m_immediateReceiveBuffer.WriteLong(io_rawBuf.ReadLong());   // sequence number
						break;

					case svc_pingrequest:
						{
							const size_t msgSize = io_rawBuf.ReadUnVarint();
							m_immediateReceiveBuffer.WriteUnVarint(msgFormatID);
							m_immediateReceiveBuffer.WriteUnVarint(msgSize);
							m_immediateReceiveBuffer.WriteChunk(io_rawBuf.ReadChunk(msgSize), msgSize);
						}
						break;

					default:
						io_rawBuf.SeekRead(io_rawBuf.ReadUnVarint(), buf_t::BT_CURRENT);    // read msg size + skip
						break;
				}
			}
			io_rawBuf.SeekRead(startOfBestEffort, buf_t::BT_START);
		}

		if (isNormalTooNew)
		{
			// Anything else in this "too new" best-effort payload will be handled after its reliable packet comes in.
			// FYI - It doesn't hurt to have a duplicate ack handled whenever the owning packet is considered "current".

			m_receiver.RegisterBestEffortPacket(header, bestEffortSize, io_rawBuf);
		}
		else if (not isHighTooOld)
		{
			m_immediateReceiveBuffer.WriteChunk(io_rawBuf.ReadChunk(bestEffortSize), bestEffortSize);
		}

		if (m_immediateReceiveBuffer.size())
		{
			m_immediateReceiveHeader = header;
			return MessageResultEnum::ACCEPT;
		}

#else // ... we're not deferring best-effort packet reception.  Do it immediately!

		m_immediateReceiveBuffer.WriteChunk(io_rawBuf.ReadChunk(bestEffortSize), bestEffortSize);
		m_immediateReceiveHeader = header;
		return MessageResultEnum::ACCEPT;

#endif

	}
	return MessageResultEnum::DEFER;
}

bool OdaMessenger::NextReceivedPacket(buf_t& io_rawBuf)
{
	if (   m_isBitBucket
	    or m_sender.GetMode()     == SequenceSender::CRITICAL_FAILURE
	    or m_senderHigh.GetMode() == SequenceSender::CRITICAL_FAILURE)
	{
		return false;
	}

	// Make sure that a high-priority immediate receive buffer goes first, even ahead of
	// any reliable packets.
	if (m_immediateReceiveBuffer.size() and (m_immediateReceiveHeader.flags & PacketHeaderType::FLAG_HIGH_PRIORITY) != 0)
	{
		io_rawBuf.swap(m_immediateReceiveBuffer);
		m_immediateReceiveBuffer.clear();

		m_receivedHeader = m_immediateReceiveHeader;
		return true;
	}

	// Now do the reliable packets.  Start with the high-priority Reliables.
	if (const auto nextHeader = m_receiverHigh.NextPacket(io_rawBuf))
	{
		m_receivedHeader = nextHeader.value();      // it's a std::optional.
		return true;
	}

	// Now standard Reliables.
	if (const auto nextHeader = m_receiver.NextPacket(io_rawBuf))
	{
		m_receivedHeader = nextHeader.value();      // it's a std::optional.
		return true;
	}

	// Finally do any best-effort mobj updates...  Please note that this can still be an
	// out-of-order reception if the best-effort update originated after a dropped or
	// jittered-out reliable packet.
	if (m_immediateReceiveBuffer.size())
	{
		io_rawBuf.swap(m_immediateReceiveBuffer);
		m_immediateReceiveBuffer.clear();

		m_receivedHeader = m_immediateReceiveHeader;
		return true;
	}

	return false;
}

void OdaMessenger::HandleAcks(buf_t& io_rawBuf)
{
	while (io_rawBuf.BytesLeftToRead() > 0)
	{
		const size_t startPosition = io_rawBuf.TellRead();
		const msg_t  messageId     = static_cast<msg_t>(io_rawBuf.ReadUnVarint());
		if (messageId == msg_ack)
		{
			const int sequence = io_rawBuf.ReadLong();
			Acknowledge(sequence);
		}
		else if (messageId == msg_ack_high)
		{
			const int sequence = io_rawBuf.ReadLong();
			AcknowledgeHigh(sequence);
		}
		else
		{
			io_rawBuf.SeekRead(startPosition, buf_t::BT_START);
			break;
		}
	}
}


//  -------------- Sending functions --------------

// TODO:  Re-implement SIMULATE_LATENCY through outgoing queue management.

void OdaMessenger::ManageBudget(int i_currentTic)
{
	if (i_currentTic != m_latchedTic)
	{
		m_latchedTic = i_currentTic;
		m_byteBudget = std::min(m_perTicBudget, m_byteBudget + m_perTicBudget);
	}
}

void OdaMessenger::Record(const buf_t& messageBuf)
{
	m_recordingBuffer += std::basic_string_view<byte>(messageBuf.ptr(), messageBuf.size());
}

size_t OdaMessenger::PackAsReliable(Packet& io_packet, const buf_t& messageBuf)
{
	if (m_recordingIsEnabled)
	{
		Record(messageBuf);
	}
	return io_packet.AddReliableMessage(messageBuf);
}

size_t OdaMessenger::PackAsUnreliable(Packet& io_packet, const buf_t& messageBuf)
{
	if (m_recordingIsEnabled)
	{
		Record(messageBuf);
	}
	return io_packet.AddUnreliableMessage(messageBuf);
}

bool OdaMessenger::CheckForCriticalTimeout(int i_currentTic)
{
	if (m_criticalSequenceTimeoutInTics > 0)
	{
		if (const SequenceQueueEntryType* oldestOutgoingUnackedEntry = m_sender.IterateUnackedPackets().Next())
		{
			if (i_currentTic > oldestOutgoingUnackedEntry->header.originatorTic + m_criticalSequenceTimeoutInTics)
			{
				m_sender.SetMode(SequenceSender::CRITICAL_FAILURE);
				return true;
			}
		}
	}
	return false;
}

void OdaMessenger::StartTicSend(int i_currentTic)
{
	// Once a second, recalculate the budget to incorporate any changes made to maxRate.
	const int ticPhase = i_currentTic % TICRATE;
	if (ticPhase == 0)
	{
		const int maxRateInBytes = m_maxRate * 1000;
		m_perTicBudget           = maxRateInBytes / TICRATE;
	}

	ManageBudget(i_currentTic);

	m_bytesSentWithReliability = 0;
	m_currentTicStartingBudget = m_byteBudget;
	m_lastSendSize = 0;

	if (m_recordingIsEnabled)
	{
		m_recordingBuffer.clear();
	}

	if (m_isBitBucket or simulated_connection)
	{
		Clear();
	}
}

size_t OdaMessenger::SendHighPriority(int i_currentTic, const netadr_t& i_dest)
{
	ManageBudget(i_currentTic);

	// First, load up the reliable and best effort data into the reliable packet.
	while (m_outgoingHighReliableQueue.SizeInMessages() > 0 and m_byteBudget > 0)
	{
		m_outgoingHighReliableQueue.Pack  ([this](const buf_t& messageBuf) { return PackAsReliable  (m_highPacket, messageBuf); });
		m_outgoingHighBestEffortQueue.Pack([this](const buf_t& messageBuf) { return PackAsUnreliable(m_highPacket, messageBuf); });

		const size_t sendSize = m_highPacket.SendHighPriority(i_currentTic, m_destinationTic, m_senderHigh, i_dest);
		m_bytesSentWithReliability += sendSize;
		m_byteBudget               -= static_cast<int>(sendSize);
	}

	// If there's still best effort data, send as much as we have budget for.  (remember, high priority has dibs!)
	size_t bytesSentBestEffort = 0;
	while (m_outgoingHighBestEffortQueue.SizeInMessages() > 0 and m_byteBudget > 0)
	{
		m_outgoingHighBestEffortQueue.Pack([this](const buf_t& messageBuf) { return PackAsUnreliable(m_highPacket, messageBuf); });

		const size_t sendSize = m_highPacket.SendHighPriority(i_currentTic, m_destinationTic, m_senderHigh, i_dest);
		bytesSentBestEffort += sendSize;
		m_byteBudget        -= static_cast<int>(sendSize);
	}
	return bytesSentBestEffort;
}

MessageResultEnum OdaMessenger::SendStandard(int i_currentTic, const netadr_t& i_dest)
{
	ManageBudget(i_currentTic);

	// Before doing anything, judge whether or not the client has become dangerously
	// non-responsive, and abort if so.
	if (CheckForCriticalTimeout(i_currentTic))
	{
		return MessageResultEnum::ABORT;
	}

	// Now send reliables, padded out to MAX_UDP_SIZE-ish with non-reliable best-effort messages.
	while (m_outgoingReliableQueue.SizeInMessages() > 0 and m_byteBudget > 0)
	{
		m_outgoingReliableQueue.Pack([this](const buf_t& messageBuf) { return PackAsReliable(m_packet, messageBuf); });

		// Now cover the case where we have leftover space enough for an unreliable portion.
		m_outgoingBestEffortQueue.Pack([this](const buf_t& messageBuf) { return PackAsUnreliable(m_packet, messageBuf); });

		const size_t sendSize = m_packet.Send(i_currentTic, m_destinationTic, m_sender, i_dest);
		m_bytesSentWithReliability += sendSize;
		m_byteBudget               -= static_cast<int>(sendSize);
	}

	// Okay, done with the "really important" stuff.  Divide up the remaining budget between best effort
	// and large message fragments.
	while (m_outgoingLargeMessageQueue.GetMessageSize() > 0 and m_byteBudget > 0)
	{
		SendFragments();

		// Now fill out the remaining space with best effort messages.
		m_outgoingBestEffortQueue.Pack([this](const buf_t& messageBuf) { return PackAsUnreliable(m_packet, messageBuf); });

		const size_t sendSize = m_packet.Send(i_currentTic, m_destinationTic, m_sender, i_dest);
		m_bytesSentWithReliability += sendSize;
		m_byteBudget               -= static_cast<int>(sendSize);
	}

	// We're out of large message fragments or didn't have any to begin with.
	// Now onto purely best-effort unreliable packets.
	while (m_outgoingBestEffortQueue.SizeInMessages() > 0 and m_byteBudget > 0)
	{
		if (static_cast<int>(m_packet.Size() + m_outgoingBestEffortQueue.Front().size()) > m_byteBudget)
		{
			break;
		}

		if (m_recordingIsEnabled)
		{
			Record(m_outgoingBestEffortQueue.Front());
		}

		if (m_packet.AddUnreliableMessage(m_outgoingBestEffortQueue.Front()))
		{
			m_outgoingBestEffortQueue.Pop();
		}
		else
		{
			if (m_packet.SizeOfReliablePortion() == 0)
			{
				const size_t bestEffortBytes = m_packet.Send(i_currentTic, m_destinationTic, m_sender, i_dest);
				m_byteBudget                -= static_cast<int>(bestEffortBytes);
			}
			else
			{
				const size_t reliableBytes = m_packet.Send(i_currentTic, m_destinationTic, m_sender, i_dest);
				m_bytesSentWithReliability  += reliableBytes;
				m_byteBudget                -= static_cast<int>(reliableBytes);
			}
		}
	}

	m_outgoingBestEffortQueue.Clear();

	// Last packet.  Send it, even if overbudget...  We'll borrow against the future.
	// If it doesn't have anything, nothing happens, we're good.
	//
	// Please note that m_packet is smart enough to not actually send the packet if
	// it contains only a header.

	const size_t lastReliableBytesSent = m_packet.SizeOfReliablePortion();
	const size_t lastTotalSent         = m_packet.Send(i_currentTic, m_destinationTic, m_sender, i_dest);
	m_byteBudget                      -= static_cast<int>(lastTotalSent);

	if (lastReliableBytesSent)
	{
		m_bytesSentWithReliability += lastTotalSent;
	}

	return m_byteBudget > 0 ? MessageResultEnum::ACCEPT : MessageResultEnum::DEFER;
}

void OdaMessenger::EndTicSend()
{
	m_lastSendSize = std::max(0, m_currentTicStartingBudget - m_byteBudget);

	const int reliableOverloadAdjustment = m_bytesSentWithReliability > m_reliableOverloadThreshold ? 1 : -1;

	m_reliableOverloadCount = std::max(0, std::min(m_reliableOverloadCount + reliableOverloadAdjustment, 10));
}

MessageResultEnum OdaMessenger::SendAll(int i_currentTic, const netadr_t& i_dest)
{
	Sender guard(*this, i_currentTic, i_dest);

	guard.SendHighPriority();
	guard.SendRetransmissions();
	return guard.SendStandard();
}

size_t OdaMessenger::SendFragments()
{
    // 1 KB because there's enough safety margin at the end for us to not have to be concerned about returning
    // fragments back to the large message queue on account of the Packet class rejecting a large fragment.
    const size_t fragmentSize = 1024;

    size_t writtenFragmentPortionSize = 0;

    while (writtenFragmentPortionSize < fragmentSize and m_outgoingLargeMessageQueue.GetMessageSize() > 0)
    {
        const size_t requestedSize = fragmentSize - writtenFragmentPortionSize;
        const auto fragmentInfo    = m_outgoingLargeMessageQueue.NextFragment(requestedSize,
                                                                              m_outgoingLargeMessageFragment.ptr());
        m_outgoingLargeMessageFragment.setcursize(fragmentInfo.size);

        // Please note that we deliberately don't add these reliable messages to the reliable queue because
        // we don't want to inadvertently wind up in a situation where the fragments are elevated in priority
        // in a subsequent tic.
        switch (fragmentInfo.state)
        {
            case FragmentationStateEnum::NONE:
                PrintFmt(PRINT_WARNING, "No fragment!  requested: {} given: {};  Clearing...\n", requestedSize, fragmentInfo.size);
                m_outgoingLargeMessageQueue.Clear();
                break;
            case FragmentationStateEnum::INVALID_FRAGMENT_SIZE:
                PrintFmt(PRINT_WARNING, "Invalid fragment size!  requested: {} given: {};  Clearing...\n", requestedSize, fragmentInfo.size);
                m_outgoingLargeMessageQueue.Clear();
                break;
            case FragmentationStateEnum::MESSAGE_OVERFLOW:
                PrintFmt(PRINT_WARNING, "Fragment message overflow!  requested: {} given: {};  Clearing...\n", requestedSize, fragmentInfo.size);
                m_outgoingLargeMessageQueue.Clear();
                break;

            case FragmentationStateEnum::FIRST_FRAGMENT:
                m_scratchpadBuffer.clear();
                MSG_Pack(m_scratchpadBuffer, MSG_LargeMessageStart   (m_outgoingLargeMessageQueue.GetMessageSize()));
                MSG_Pack(m_scratchpadBuffer, MSG_LargeMessageFragment(m_outgoingLargeMessageFragment.ptr(),
                                                                      m_outgoingLargeMessageFragment.size()));
                writtenFragmentPortionSize += PackAsReliable(m_packet, m_scratchpadBuffer);
                break;

            case FragmentationStateEnum::CONTINUATION_FRAGMENT:
                m_scratchpadBuffer.clear();
                MSG_Pack(m_scratchpadBuffer, MSG_LargeMessageFragment(m_outgoingLargeMessageFragment.ptr(),
                                                                      m_outgoingLargeMessageFragment.size()));
                writtenFragmentPortionSize += PackAsReliable(m_packet, m_scratchpadBuffer);
                break;

            case FragmentationStateEnum::LAST_FRAGMENT:
                m_scratchpadBuffer.clear();
                MSG_Pack(m_scratchpadBuffer, MSG_LargeMessageFragment(m_outgoingLargeMessageFragment.ptr(),
                                                                      m_outgoingLargeMessageFragment.size()));
                MSG_Pack(m_scratchpadBuffer, odaproto::LargeMessageEnd());
                writtenFragmentPortionSize += PackAsReliable(m_packet, m_scratchpadBuffer);
                break;

            case FragmentationStateEnum::ONE_SHOT:
                // This odd case fires if someone puts a small message into the large message queue.
                // The fragment itself is a whole message, just put it into the packet.
                writtenFragmentPortionSize += PackAsReliable(m_packet, m_outgoingLargeMessageFragment);
                break;
            }
        }
    return writtenFragmentPortionSize;
}

size_t OdaMessenger::SendRetransmissions(int i_currentTic, const netadr_t& i_dest)
{
	if (m_isBitBucket)
	{
		m_sender.Clear();
		m_senderHigh.Clear();
	}

	ManageBudget(i_currentTic);

	// Gather metrics.  Note that we use the standard reliable sender for the metrics when it comes to
	// throttling, because that's the one that completely dominates the bandwidth usage.
	m_unackedGrowth       += m_sender.GetPendingAckCount() > m_previousUnackedCount ? 1 : -1;
	m_unackedGrowth        = std::max(0, m_unackedGrowth);
	m_previousUnackedCount = m_sender.GetPendingAckCount();

	if (m_unackedGrowth > 10 && m_sender.GetMode() == SequenceSender::NORMAL)
	{
		m_sender.SetMode(SequenceSender::RECOVERY);
	}
	else if (m_unackedGrowth == 0 and m_sender.GetMode() == SequenceSender::RECOVERY)
	{
		m_sender.SetMode(SequenceSender::NORMAL);
	}

	if (m_sender.GetMode() == SequenceSender::RECOVERY)
	{
		m_retransmitDelayInTics = 0;
	}

	m_noncontiguousRetransmitCount = 0;
	int retransmissionsSent = 0;
	int bytesSent = 0;

	auto RetransmitReliables = [& bytesSent,
	                            & retransmissionsSent,
	                            & m_maxPacketsPerRetransmission = this->m_maxPacketsPerRetransmission,
	                            & m_byteBudget                  = this->m_byteBudget,
	                            & m_noncontiguousRetransmitCount= this->m_noncontiguousRetransmitCount,
	                            & i_currentTic,
	                            & i_dest] (SequenceSender& io_sender, Packet& io_packet, int i_retransmitDelayTics)
	{
		auto                    iter           = io_sender.IterateUnackedPackets();
		SequenceQueueEntryType* sendQueueEntry = iter.Next();

		// If we have retransmissions, setup previousPacketSeq to appear that the first retransmitted
		// packet counts as the first of a contiguous run of packets.
		int previousPacketSeq = sendQueueEntry ? sendQueueEntry->header.sequence - 1 : -1;

		for (; sendQueueEntry != nullptr; sendQueueEntry = iter.Next())
		{
			// i_retransmitDelayTics used to be constrained here via std::min(i_retransmitDelayTics, 5).
			// I wish I had documented exactly why it was not allowed to be more than 5 for quite a while
			// during development.
			//
			// In any case, natural scaling works well now, probably because we have a working throttle.
			if (i_currentTic >= (i_retransmitDelayTics + sendQueueEntry->header.originatorTic) or sendQueueEntry->lastRetransmitTic != -1)
			{
				if (++retransmissionsSent > m_maxPacketsPerRetransmission or m_byteBudget <= 0)
				{
					break;
				}
				m_noncontiguousRetransmitCount += previousPacketSeq != sendQueueEntry->header.sequence - 1 ? 1 : 0;
				previousPacketSeq = sendQueueEntry->header.sequence;

				sendQueueEntry->lastRetransmitTic = i_currentTic;
				const int resendSize = static_cast<int>(io_packet.ReSend(sendQueueEntry->header.originatorTic,
				                                                         sendQueueEntry->header.destinationTic,
				                                                         sendQueueEntry->header.sequence,
				                                                         sendQueueEntry->buf,
				                                                         i_dest));
				bytesSent    += resendSize;
				m_byteBudget -= resendSize;
			}
		}
	};

	RetransmitReliables(m_senderHigh, m_highPacket, 1);
	RetransmitReliables(m_sender,     m_packet,     m_retransmitDelayInTics);

	return bytesSent;
}

bool OdaMessenger::Acknowledge(int sequence)
{
	const bool isFreshAck = m_sender.Acknowledge(sequence);
	if (isFreshAck)
	{
		if (m_sender.GetMode() == SequenceSender::RECOVERY and m_sender.GetPendingAckCount() < m_maxPacketsPerRetransmission)
		{
			m_sender.SetMode(SequenceSender::NORMAL);
		}
	}
	return isFreshAck;
}

bool OdaMessenger::AcknowledgeHigh(int sequence)
{
	return m_senderHigh.Acknowledge(sequence);
}
