import asyncio
import socket
import struct
import time
import math

def alignOSCBytearray(data):
    padding = (4 - (len(data) % 4)) % 4
    data.extend(b'\x00' * padding)

def alignOSCOffset(offset):
    return (offset + 3) & ~3

# Bundle time tags are NTP's: seconds since 1900 in the upper 32 bits, the
# fraction in the lower. 1 means "immediately".
NTP_EPOCH_OFFSET = 2208988800  # seconds from 1900 to 1970
IMMEDIATELY = 1

def unixToTimeTag(ts):
    seconds = ts + NTP_EPOCH_OFFSET
    whole = int(seconds)
    return (whole << 32) | int((seconds - whole) * (1 << 32))

def timeTagToUnix(tag):
    if tag == IMMEDIATELY:
        return 0.0
    return (tag >> 32) - NTP_EPOCH_OFFSET + (tag & 0xFFFFFFFF) / (1 << 32)

class OSCSerializer:
    sInt32 = struct.Struct(">i")
    sInt64 = struct.Struct(">q")
    sUInt64 = struct.Struct(">Q")
    sFloat32 = struct.Struct(">f")
    sFloat64 = struct.Struct(">d")
    
    def _encodeArguments(self, parameters, tags, payload):
        # Lists and tuples are OSC 1.1 arrays: [ and ] around their items.
        for entry in parameters:
            t = type(entry)
            if t == int:
                tags.extend(b"i")
                payload.extend(self.sInt32.pack(entry))
            
            elif t == float:
                tags.extend(b"f")
                payload.extend(self.sFloat32.pack(entry))
            
            elif t == str:
                tags.extend(b"s")
                payload.extend(entry.encode("utf-8"))
                payload.extend(b"\0")
                alignOSCBytearray(payload)
            
            elif t in (bytes, bytearray):
                tags.extend(b"b")
                payload.extend(self.sInt32.pack(len(entry)))
                payload.extend(entry)
                alignOSCBytearray(payload)
            
            elif t == bool:
                tags.extend(b"T" if entry else b"F")
            
            elif entry is None:
                tags.extend(b"N")
            
            elif t in (list, tuple):
                tags.extend(b"[")
                self._encodeArguments(entry, tags, payload)
                tags.extend(b"]")
            
            else:
                raise ValueError(f"Unsupported type to encode {t}")
    
    def encode(self, address, *parameters):
        result = bytearray()
        if isinstance(address, str):
            result.extend(address.encode('utf-8'))
        
        else:
            result.extend(address)
        
        result.extend(b"\0")
        alignOSCBytearray(result)
        
        tags = bytearray(b",")
        payload = bytearray()
        self._encodeArguments(parameters, tags, payload)
        
        result.extend(tags)
        result.extend(b"\0")  # Terminate type tag string
        alignOSCBytearray(result)
        result.extend(payload)
        
        return bytes(result)
    
    def decode(self, data):
        size = len(data)
        if size == 0:
            raise ValueError("Empty data")
            
        # Find address
        end = data.find(b'\0')
        if end == -1:
            raise ValueError("Invalid address termination")
        
        address = data[:end].decode('utf-8', errors='replace')
        
        end = alignOSCOffset(end + 1)
        # OSC 1.0 lets the oldest senders leave out the type tags.
        if end >= size:
            return address, []
        
        if data[end] != ord(','):
            raise ValueError("Expected ',' after address")
            
        # Find type tags
        start = end + 1
        end = data.find(b'\0', start)
        if end == -1:
            raise ValueError("Invalid type tag termination")
        
        structure = data[start:end].decode('ascii')
        
        start = alignOSCOffset(end + 1)
        parameters = []
        # Arrays nest: the list being filled is the innermost open one.
        stack = [parameters]
        
        for entry in structure:
            parameters = stack[-1]
            # T, F, N, [ and ] carry no data, so they may come at the very end.
            if entry in "ifsbhdt" and start >= size:
                raise ValueError("Unexpected end of data")

            if entry in "if" and start + 4 > size:
                raise ValueError("Unexpected end of data")

            if entry in "hdt" and start + 8 > size:
                raise ValueError("Unexpected end of data")

            if entry == "[":
                inner = []
                parameters.append(inner)
                stack.append(inner)
            
            elif entry == "]":
                if len(stack) == 1:
                    raise ValueError("']' without '['")
                stack.pop()
            
            elif entry == "h":
                parameters.append(self.sInt64.unpack_from(data, start)[0])
                start += 8
            
            elif entry == "d":
                parameters.append(self.sFloat64.unpack_from(data, start)[0])
                start += 8
            
            elif entry == "t":
                parameters.append(self.sUInt64.unpack_from(data, start)[0])
                start += 8

            elif entry == "i":
                parameters.append(self.sInt32.unpack_from(data, start)[0])
                start += 4
            
            elif entry == "f":
                parameters.append(self.sFloat32.unpack_from(data, start)[0])
                start += 4
            
            elif entry == "s":
                end = data.find(b'\0', start)
                if end == -1:
                    raise ValueError("Invalid string termination")
                parameters.append(data[start:end].decode("utf-8", errors="replace"))
                start = alignOSCOffset(end + 1)
            
            elif entry == "b":
                if start + 4 > size:
                    raise ValueError("Invalid blob length")
                
                dlen = self.sInt32.unpack_from(data, start)[0]
                start += 4
                if start + dlen > size:
                    raise ValueError("Blob data too short")
                
                parameters.append(data[start:start + dlen])
                start = alignOSCOffset(start + dlen)
            
            elif entry == "T":
                parameters.append(True)
            
            elif entry == "F":
                parameters.append(False)
            
            elif entry == "N":
                parameters.append(None)
            
            else:
                raise ValueError(f"Unknown type tag: {entry}")
        
        if len(stack) != 1:
            raise ValueError("'[' without ']'")
        
        return address, stack[0]
    
    def bundle(self, *messages, ts=None):
        # `ts`: when to act on it, in Unix seconds (None: immediately).
        if not messages:
            return b""
        
        if len(messages) == 1:
            return self.encode(*messages[0])
        
        result = bytearray(b"#bundle\0")
        result.extend(self.sUInt64.pack(IMMEDIATELY if ts is None else unixToTimeTag(ts)))
        
        for entry in messages:
            data = self.encode(*entry)
            result.extend(self.sInt32.pack(len(data)))
            result.extend(data)
        
        return bytes(result)
    
    def unbundle(self, data, depth=0):
        # (ts, messages): ts is None for a lone message, else the bundle's
        # time in Unix seconds (0.0: immediately). Bundles inside bundles
        # give their messages in order.
        if not data:
            return None, []
            
        if not data.startswith(b"#bundle\0"):
            return None, [self.decode(data)]
        
        if depth >= 8:
            raise ValueError("Bundles nested too deep")
        
        if len(data) < 16:
            raise ValueError("Bundle too short")
            
        ts = timeTagToUnix(self.sUInt64.unpack_from(data, 8)[0])
        result = []
        start = 16
        
        while start < len(data):
            if start + 4 > len(data):
                raise ValueError("Invalid bundle element size")
            
            size = self.sInt32.unpack_from(data, start)[0]
            start += 4
            if size < 0 or start + size > len(data):
                raise ValueError("Bundle element exceeds data")
            
            _, messages = self.unbundle(data[start:start + size], depth + 1)
            result.extend(messages)
            start += size
        
        return ts, result

class OSCAsyncServer:
    # `on_message(address, params)` is called for each message received
    # (those in bundles too); without one, they're printed.
    def __init__(self, listen_port = 9001, broadcast_port = 9000, host = '127.0.0.1',
                 on_message = None):
        self.listen_port = listen_port
        self.broadcast_port = broadcast_port
        self.host = host
        self.serializer = OSCSerializer()
        self.on_message = on_message
        self.transport = None
        self.started = asyncio.Event()

    async def start(self):
        try:
            loop = asyncio.get_running_loop()
            self.transport, _ = await loop.create_datagram_endpoint(
                lambda: self, local_addr=(self.host, self.listen_port),
                              remote_addr=(self.host, self.broadcast_port)
            )
            print(f"OSC Server listening on {self.host}:{self.listen_port}")
            self.started.set()
            await self._run_forever()
            
        except Exception as e:
            print(f"Server error: {e}")
        
        finally:
            self.stop()

    def connection_made(self, transport):
        self.transport = transport
    
    def connection_lost(self, transport):
        pass

    def datagram_received(self, data, addr):
        try:
            ts, messages = self.serializer.unbundle(data)
            if self.on_message is not None:
                for address, params in messages:
                    self.on_message(address, params)
            elif ts is not None:
                print(f"Received bundle with timestamp {ts}:")
                for address, params in messages:
                    print(f"  {address}: {params}")
            else:
                address, params = messages[0]
                print(f"Received message {address}: {params}")
        
        except ValueError as e:
            print(f"Failed to decode OSC message: {e}")
        
        except Exception as e:
            print(f"Receive error: {e}")

    def error_received(self, exc):
        print(f"Socket error: {exc}")

    async def _run_forever(self):
        try:
            await asyncio.Event().wait()
        
        except asyncio.CancelledError:
            pass

    def stop(self):
        if self.transport:
            self.transport.close()
            self.transport = None
        
        print("OSC Server stopped")

    async def send_message(self, address, *params):
        try:
            data = self.serializer.encode(address, *params)
            self.transport.sendto(data)
            print(f"Sent message {address}: {params}")
        
        except Exception as e:
            print(f"Send error: {e}")

async def main():
    server = OSCAsyncServer(listen_port=9001, broadcast_port=9000)
    
    server_task = asyncio.create_task(server.start())
    
    try:
        counter = 0
        while True:
            await server.send_message(f"/avatar/parameters/size", counter % 2 == 0)
            print(f"Main loop iteration {counter}")
            counter += 1
            await asyncio.sleep(0.1)
    
    except (KeyboardInterrupt, asyncio.CancelledError):
        print("Cancelling server task and shutting down")
        server_task.cancel()
        server.stop()
        # Wait for the server task to complete cleanup
        try:
            await server_task
        
        except asyncio.CancelledError:
            pass

if __name__ == "__main__":
    asyncio.run(main())
