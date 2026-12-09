import asyncio
import sys

from bleak import BleakClient


async def main(address):
    prefix = "7e4c2a10-8b31-4f9d-a600-00000000"
    async with BleakClient(address) as client:
        for profile, frequency in ((2, 864100000), (3, 915000000), (1, 433175000)):
            await client.write_gatt_char(prefix + "0010", bytes([profile]), response=True)
            value = await client.read_gatt_char(prefix + "0010")
            assert len(value) == 18, (profile, value.hex())
            assert value[0] == profile, (profile, value.hex())
            assert int.from_bytes(value[1:5], "big") == frequency, value.hex()
            print(profile, frequency, value.hex(), flush=True)
        for power in (12, 22, 10):
            await client.write_gatt_char(prefix + "0011", bytes([power]), response=True)
            assert await client.read_gatt_char(prefix + "0011") == bytes([power])
            value = await client.read_gatt_char(prefix + "0010")
            assert len(value) == 18 and value[5] == power, value.hex()
        notifications = []
        await client.start_notify(prefix + "0032", lambda _, value: notifications.append(bytes(value)))
        await client.write_gatt_char(prefix + "0010", b"\x04", response=True)
        value = await client.read_gatt_char(prefix + "0010")
        assert len(value) == 18 and value[0] == 1, value.hex()
        status = await client.read_gatt_char(prefix + "0032")
        assert status[9] == 2, status.hex()
        await asyncio.sleep(0.5)
        assert notifications, "No status notification after rejected profile"
        await client.stop_notify(prefix + "0032")
        print("Power readback, rejected profile and status notifications passed", flush=True)


if __name__ == "__main__":
    asyncio.run(main(sys.argv[1]))
