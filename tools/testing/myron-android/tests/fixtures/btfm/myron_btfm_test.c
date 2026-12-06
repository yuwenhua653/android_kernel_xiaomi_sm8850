// SPDX-License-Identifier: GPL-2.0-only
/* QEMU fixture. Exercise codec registration without touching WCN radio registers. */
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <soc/soundwire.h>
#include <sound/soc.h>

static const char * const names[] = {
	"btaudio_rx", "btaudio_tx", "btaudio_tx2", "btaudio_fm_tx",
};
static struct swr_master master;
static struct snd_soc_dai_link_component cpu = COMP_CPU("snd-soc-dummy-dai");
static struct snd_soc_dai_link_component platform = COMP_PLATFORM("snd-soc-dummy");
static struct snd_soc_dai_link_component codecs[ARRAY_SIZE(names)];
static struct snd_soc_dai_link links[ARRAY_SIZE(names)];
static struct snd_soc_card card = {
	.name = "myron-wcn-test", .owner = THIS_MODULE,
	.dai_link = links, .num_links = ARRAY_SIZE(links),
};

static int card_probe(struct platform_device *pdev)
{
	card.dev = &pdev->dev;
	return devm_snd_soc_register_card(&pdev->dev, &card);
}
static struct platform_driver card_driver = {
	.probe = card_probe,
	.driver.name = "myron-wcn-card-test",
};

static int check_bind(void)
{
	struct platform_device *pdev;
	int i, ret;

	INIT_LIST_HEAD(&master.list);
	master.bus_num = 126;
	master.dev.of_node = of_find_node_by_path("/myron-test-swr");
	if (!master.dev.of_node)
		return -ENODEV;
	ret = swr_register_master(&master);
	if (ret)
		goto put_node;
	ret = of_register_swr_devices(&master);
	if (ret)
		goto unregister;
	for (i = 0; i < ARRAY_SIZE(names); i++) {
		if (!snd_soc_find_dai_with_mutex(&codecs[i])) {
			ret = -ENODEV;
			goto unregister;
		}
	}
	pdev = platform_device_register_simple(card_driver.driver.name, -1, NULL, 0);
	if (IS_ERR(pdev)) {
		ret = PTR_ERR(pdev);
		goto unregister;
	}
	if (!pdev->dev.driver || !card.instantiated || !card.snd_card)
		ret = -ENODEV;
	platform_device_unregister(pdev);
unregister:
	swr_unregister_master(&master);
	for (i = 0; i < ARRAY_SIZE(names); i++)
		if (snd_soc_find_dai_with_mutex(&codecs[i]))
			ret = -EBUSY;
put_node:
	of_node_put(master.dev.of_node);
	memset(&master, 0, sizeof(master));
	return ret;
}

static int __init myron_btfm_test_init(void)
{
	int i, ret;

	for (i = 0; i < ARRAY_SIZE(names); i++) {
		codecs[i].name = "btfmcodec_dev";
		codecs[i].dai_name = names[i];
		if (snd_soc_find_dai_with_mutex(&codecs[i]))
			return -EBUSY;
		links[i].name = names[i];
		links[i].stream_name = names[i];
		links[i].cpus = &cpu;
		links[i].num_cpus = 1;
		links[i].platforms = &platform;
		links[i].num_platforms = 1;
		links[i].codecs = &codecs[i];
		links[i].num_codecs = 1;
		links[i].playback_only = !i;
		links[i].capture_only = !!i;
	}
	ret = platform_driver_register(&card_driver);
	if (ret)
		return ret;
	ret = check_bind();
	if (!ret)
		ret = check_bind();
	platform_driver_unregister(&card_driver);
	if (!ret)
		pr_info("MYRON_VM_WCN_CARD_OK\n");
	return ret;
}
module_init(myron_btfm_test_init);
MODULE_DESCRIPTION("Myron SoundWire codec and ASoC card binding regression");
MODULE_LICENSE("GPL");
