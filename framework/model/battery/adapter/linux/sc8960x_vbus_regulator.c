/*
 * Copyright (C) 2026 HiHope Open Source Organization .
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 * http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

/*
 * Minimal OTG VBUS regulator provider for the SC8960x charger.
 *
 * Why this file exists
 * --------------------
 * The "otg-vbus" regulator lives on the charger@6b device tree node and is
 * provided by the full Linux charger driver (drivers/power/supply/sc8960x-charger.c,
 * sc8960x_charger_register_vbus_regulator()).  It is the ONLY provider of that
 * regulator, and both the USB-PD controller (pmic_pd) and the USB3 controller
 * take it as their "vbus-supply".
 *
 * Removing the charger driver therefore breaks the deferred-probe chain:
 *
 *   otg-vbus  ->  64400000.spi:pmic@0:pd@e00  ->  31890000.dptx  ->  DRM card0
 *
 * and "drm_dev_register()" is never reached, so /dev/dri never appears, the
 * composer cannot open the DRM device, RenderService ends up with zero display
 * clients and the boot animation waits forever for a screen.  The visible
 * symptom is the board sitting on the bootloader logo.
 *
 * What this driver does
 * ---------------------
 * It binds to the same I2C node and registers the same regulator, but it only
 * drives the "otg-enable-gpio" - exactly what the original driver does when
 * SC8960X_USE_GPIO_DCDC_CONTROL is 1 (which it is on this platform).  It never
 * transfers anything on the I2C bus, so it does not conflict with the HDF
 * SC8960x service that owns the chip transfers.
 *
 * NOTE: this driver and the original Linux charger driver share the
 * "sc,sc8960x_chg" compatible, so they can NOT be built in at the same time.
 * The i2c core binds whichever driver registered first, which is not
 * something to rely on.  Keep exactly one of them.
 */

#include <linux/gpio/consumer.h>
#include <linux/i2c.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/regulator/driver.h>

#define SC8960X_VBUS_VOLTAGE_UV 5000000

struct sc8960x_vbus {
	struct i2c_client *client;
	struct gpio_desc *otg_gpiod;
};

static int sc8960x_vbus_enable(struct regulator_dev *rdev)
{
	struct sc8960x_vbus *vbus = rdev_get_drvdata(rdev);

	if (vbus == NULL || vbus->otg_gpiod == NULL) {
		return -ENODEV;
	}
	gpiod_set_value_cansleep(vbus->otg_gpiod, 1);
	return 0;
}

static int sc8960x_vbus_disable(struct regulator_dev *rdev)
{
	struct sc8960x_vbus *vbus = rdev_get_drvdata(rdev);

	if (vbus == NULL || vbus->otg_gpiod == NULL) {
		return -ENODEV;
	}
	gpiod_set_value_cansleep(vbus->otg_gpiod, 0);
	return 0;
}

static int sc8960x_vbus_is_enabled(struct regulator_dev *rdev)
{
	struct sc8960x_vbus *vbus = rdev_get_drvdata(rdev);

	if (vbus == NULL || vbus->otg_gpiod == NULL) {
		return -ENODEV;
	}
	return gpiod_get_value_cansleep(vbus->otg_gpiod);
}

static const struct regulator_ops sc8960x_vbus_ops = {
	.enable = sc8960x_vbus_enable,
	.disable = sc8960x_vbus_disable,
	.is_enabled = sc8960x_vbus_is_enabled,
};

static const struct regulator_desc sc8960x_vbus_desc = {
	.name = "otg-vbus",
	.of_match = "otg-vbus",
	.type = REGULATOR_VOLTAGE,
	.owner = THIS_MODULE,
	.ops = &sc8960x_vbus_ops,
	.fixed_uV = SC8960X_VBUS_VOLTAGE_UV,
	.n_voltages = 1,
};

static int sc8960x_vbus_probe(struct i2c_client *client)
{
	struct device *dev = &client->dev;
	struct sc8960x_vbus *vbus;
	struct regulator_config cfg = { 0 };
	struct regulator_dev *rdev;
	int ret;

	vbus = devm_kzalloc(dev, sizeof(*vbus), GFP_KERNEL);
	if (vbus == NULL) {
		return -ENOMEM;
	}
	vbus->client = client;

	/* Same request as the original charger driver: "otg-enable-gpio", idled low. */
	vbus->otg_gpiod = devm_gpiod_get_optional(dev, "otg-enable", GPIOD_OUT_LOW);
	if (IS_ERR(vbus->otg_gpiod)) {
		ret = PTR_ERR(vbus->otg_gpiod);
		dev_err(dev, "failed to get otg-enable gpio: %d\n", ret);
		return ret;
	}
	if (vbus->otg_gpiod == NULL) {
		dev_err(dev, "otg-enable-gpio is missing, cannot provide otg-vbus\n");
		return -ENODEV;
	}

	cfg.dev = dev;
	cfg.driver_data = vbus;
	rdev = devm_regulator_register(dev, &sc8960x_vbus_desc, &cfg);
	if (IS_ERR(rdev)) {
		dev_err(dev, "failed to register otg-vbus regulator: %d\n", PTR_ERR(rdev));
		return PTR_ERR(rdev);
	}

	dev_info(dev, "otg-vbus regulator registered (GPIO only, no chip access)\n");
	return 0;
}

static const struct of_device_id sc8960x_vbus_of_match[] = {
	{ .compatible = "sc,sc8960x_chg", },
	{ .compatible = "sc,sc8960x_slave_chg", },
	{ }
};
MODULE_DEVICE_TABLE(of, sc8960x_vbus_of_match);

static struct i2c_driver sc8960x_vbus_driver = {
	.driver = {
		.name = "sc8960x_vbus",
		.of_match_table = sc8960x_vbus_of_match,
	},
	.probe = sc8960x_vbus_probe,
};
module_i2c_driver(sc8960x_vbus_driver);

MODULE_AUTHOR("OpenHarmony");
MODULE_DESCRIPTION("SC8960x OTG VBUS regulator provider");
MODULE_LICENSE("GPL v2");
