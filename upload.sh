./build.sh
sudo openocd -f interface/stlink.cfg -f target/nrf52.cfg -c init -c "reset halt" -c "flash write_image erase uECG_v5/build/uECG5.hex" -c "reset" -c exit
