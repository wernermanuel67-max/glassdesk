import AVFoundation
import CoreMedia
import Foundation
import VideoToolbox

/// Reassembles UDP MSSV fragments into Annex-B H.264 frames and feeds them directly
/// into AVSampleBufferDisplayLayer for hardware-accelerated A12 decoding (<5 ms).
final class H264StreamDecoder {
    private struct PartialFrame {
        let packetCount: Int
        let ptsUs: UInt64
        let isKeyframe: Bool
        var chunks: [Data?]
        var receivedCount: Int = 0
    }

    weak var displayLayer: AVSampleBufferDisplayLayer?
    var onRequestKeyframe: (() -> Void)?
    var onStatsUpdate: ((_ fps: Int, _ dropped: Int) -> Void)?

    private var activeFrameId: UInt32 = 0
    private var activeFrame: PartialFrame?
    private var formatDescription: CMVideoFormatDescription?
    private var lastSps: Data?
    private var lastPps: Data?

    private var decodedInWindow: Int = 0
    private var droppedTotal: Int = 0
    private var lastStatsTime: CFAbsoluteTime = CFAbsoluteTimeGetCurrent()
    private var lastKeyframeReqTime: CFAbsoluteTime = 0

    func reset() {
        activeFrameId = 0
        activeFrame = nil
        formatDescription = nil
        lastSps = nil
        lastPps = nil
        decodedInWindow = 0
        droppedTotal = 0
        displayLayer?.flushAndRemoveImage()
    }

    func ingestUdpDatagram(_ data: Data) {
        guard let hdr = ProtocolCodec.decodeVideoHeader(data) else { return }
        let payloadStart = MSSVideoPacketHeader.size
        let payloadEnd = payloadStart + Int(hdr.payloadSize)
        guard payloadEnd <= data.count, hdr.packetCount > 0, hdr.packetIndex < hdr.packetCount else { return }

        let chunk = data.subdata(in: payloadStart..<payloadEnd)

        if hdr.frameId < activeFrameId {
            return  // Stale out-of-order packet
        }

        if hdr.frameId > activeFrameId {
            if let unfinished = activeFrame, unfinished.receivedCount < unfinished.packetCount {
                droppedTotal += 1
                requestKeyframeThrottled()
            }
            activeFrameId = hdr.frameId
            activeFrame = PartialFrame(
                packetCount: Int(hdr.packetCount),
                ptsUs: hdr.ptsUs,
                isKeyframe: hdr.isKeyframe,
                chunks: Array(repeating: nil, count: Int(hdr.packetCount))
            )
        }

        guard var frame = activeFrame else { return }
        let idx = Int(hdr.packetIndex)
        if frame.chunks[idx] == nil {
            frame.chunks[idx] = chunk
            frame.receivedCount += 1
        }
        activeFrame = frame

        if frame.receivedCount == frame.packetCount {
            var fullAnnexB = Data()
            for part in frame.chunks {
                if let p = part { fullAnnexB.append(p) }
            }
            activeFrame = nil
            decodeAnnexBFrame(fullAnnexB, ptsUs: frame.ptsUs)
        }
    }

    private func requestKeyframeThrottled() {
        let now = CFAbsoluteTimeGetCurrent()
        if now - lastKeyframeReqTime >= 0.5 {
            lastKeyframeReqTime = now
            onRequestKeyframe?()
        }
    }

    private func decodeAnnexBFrame(_ annexB: Data, ptsUs: UInt64) {
        let nalUnits = extractNALUnits(from: annexB)
        guard !nalUnits.isEmpty else { return }

        var videoSlices: [Data] = []
        var paramsUpdated = false

        for nalu in nalUnits {
            guard let firstByte = nalu.first else { continue }
            let nalType = firstByte & 0x1F
            switch nalType {
            case 7:  // SPS
                if lastSps != nalu {
                    lastSps = nalu
                    paramsUpdated = true
                }
            case 8:  // PPS
                if lastPps != nalu {
                    lastPps = nalu
                    paramsUpdated = true
                }
            case 1, 5:  // Non-IDR or IDR slice
                videoSlices.append(nalu)
            default:
                break
            }
        }

        if paramsUpdated, let sps = lastSps, let pps = lastPps {
            formatDescription = makeFormatDescription(sps: sps, pps: pps)
        }

        guard let fmt = formatDescription, !videoSlices.isEmpty else {
            requestKeyframeThrottled()
            return
        }

        // Convert Annex-B NAL units to 4-byte length-prefixed AVCC buffer for VideoToolbox / AVSampleBufferDisplayLayer
        var avccData = Data()
        for slice in videoSlices {
            var lengthBE = UInt32(slice.count).bigEndian
            withUnsafeBytes(of: &lengthBE) { avccData.append(contentsOf: $0) }
            avccData.append(slice)
        }

        enqueueSampleBuffer(avccData: avccData, formatDescription: fmt, ptsUs: ptsUs)
    }

    private func makeFormatDescription(sps: Data, pps: Data) -> CMVideoFormatDescription? {
        var fmt: CMVideoFormatDescription?
        let status: OSStatus = sps.withUnsafeBytes { spsPtr in
            pps.withUnsafeBytes { ppsPtr in
                guard let spsBase = spsPtr.baseAddress?.assumingMemoryBound(to: UInt8.self),
                      let ppsBase = ppsPtr.baseAddress?.assumingMemoryBound(to: UInt8.self) else {
                    return -1
                }
                let pointers: [UnsafePointer<UInt8>] = [spsBase, ppsBase]
                let sizes: [Int] = [sps.count, pps.count]
                return CMVideoFormatDescriptionCreateFromH264ParameterSets(
                    allocator: kCFAllocatorDefault,
                    parameterSetCount: 2,
                    parameterSetPointers: pointers,
                    parameterSetSizes: sizes,
                    nalUnitHeaderLength: 4,
                    formatDescriptionOut: &fmt
                )
            }
        }
        return status == noErr ? fmt : nil
    }

    private func enqueueSampleBuffer(avccData: Data, formatDescription: CMVideoFormatDescription, ptsUs: UInt64) {
        var blockBuffer: CMBlockBuffer?
        let count = avccData.count
        guard CMBlockBufferCreateWithMemoryBlock(
            allocator: kCFAllocatorDefault,
            memoryBlock: nil,
            blockLength: count,
            blockAllocator: kCFAllocatorDefault,
            customBlockSource: nil,
            offsetToData: 0,
            dataLength: count,
            flags: 0,
            blockBufferOut: &blockBuffer
        ) == kCMBlockBufferNoErr, let block = blockBuffer else { return }

        avccData.withUnsafeBytes { rawPtr in
            if let base = rawPtr.baseAddress {
                CMBlockBufferReplaceDataBytes(with: base, blockBuffer: block, offsetIntoDestination: 0, dataLength: count)
            }
        }

        var sampleSize = count
        var sampleBuffer: CMSampleBuffer?
        var timing = CMSampleTimingInfo(
            duration: CMTime.invalid,
            presentationTimeStamp: CMTime(value: CMTimeValue(ptsUs), timescale: 1_000_000),
            decodeTimeStamp: CMTime.invalid
        )

        guard CMSampleBufferCreateReady(
            allocator: kCFAllocatorDefault,
            dataBuffer: block,
            formatDescription: formatDescription,
            sampleCount: 1,
            sampleTimingEntryCount: 1,
            sampleTimingArray: &timing,
            sampleSizeEntryCount: 1,
            sampleSizeArray: &sampleSize,
            sampleBufferOut: &sampleBuffer
        ) == noErr, let sbuf = sampleBuffer else { return }

        // Display immediately for lowest possible latency
        if let attachments = CMSampleBufferGetSampleAttachmentsArray(sbuf, createIfNecessary: true) {
            let dict = unsafeBitCast(CFArrayGetValueAtIndex(attachments, 0), to: CFMutableDictionary.self)
            CFDictionarySetValue(
                dict,
                Unmanaged.passUnretained(kCMSampleAttachmentKey_DisplayImmediately).toOpaque(),
                Unmanaged.passUnretained(kCFBooleanTrue).toOpaque()
            )
        }

        DispatchQueue.main.async { [weak self] in
            guard let self, let layer = self.displayLayer else { return }
            if layer.status == .failed {
                layer.flush()
            }
            layer.enqueue(sbuf)
            self.decodedInWindow += 1

            let now = CFAbsoluteTimeGetCurrent()
            if now - self.lastStatsTime >= 1.0 {
                let fps = self.decodedInWindow
                let dropped = self.droppedTotal
                self.decodedInWindow = 0
                self.lastStatsTime = now
                self.onStatsUpdate?(fps, dropped)
            }
        }
    }

    private func extractNALUnits(from data: Data) -> [Data] {
        var units: [Data] = []
        let bytes = [UInt8](data)
        let count = bytes.count
        var i = 0
        var nalStart = -1

        while i < count {
            var scLen = 0
            if i + 3 < count && bytes[i] == 0 && bytes[i + 1] == 0 && bytes[i + 2] == 0 && bytes[i + 3] == 1 {
                scLen = 4
            } else if i + 2 < count && bytes[i] == 0 && bytes[i + 1] == 0 && bytes[i + 2] == 1 {
                scLen = 3
            }

            if scLen > 0 {
                if nalStart >= 0 && i > nalStart {
                    units.append(Data(bytes[nalStart..<i]))
                }
                i += scLen
                nalStart = i
            } else {
                i += 1
            }
        }

        if nalStart >= 0 && nalStart < count {
            units.append(Data(bytes[nalStart..<count]))
        }
        return units
    }
}
