import {co2, humidity, identify, numeric, temperature} from 'zigbee-herdsman-converters/lib/modernExtend';

const reporting = {min: '10_SECONDS', max: '5_MINUTES'};

export default {
    zigbeeModel: ['HomeAirSensorV1'],
    model: 'HomeAirSensorV1',
    vendor: 'Home Air Sensor',
    description: 'USB Zigbee router air-quality sensor (SHT45, SCD41, SGP40)',
    extend: [
        temperature({reporting: {...reporting, change: 10}}),
        humidity({reporting: {...reporting, change: 50}}),
        co2({reporting: {...reporting, change: 0.00002}}),
        numeric({
            name: 'voc_index',
            cluster: 'genAnalogInput',
            attribute: 'presentValue',
            description: 'SGP40 VOC index',
            unit: 'VOC index',
            access: 'STATE_GET',
            reporting: {...reporting, change: 5},
            valueMin: 1,
            valueMax: 500,
            precision: 0,
        }),
        identify(),
    ],
};
