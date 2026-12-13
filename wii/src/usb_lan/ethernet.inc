/* Adapted from dsoublet/SlippWii kernel/rtlnet/rtlk.c. */
void rtlk_rx_frame(const u8 *frame, u32 len)
{
	struct pbuf *p;
	if (len < 14 || len > MAX_FRAME) {
		st.rx_errors++;
		return;
	}
	p = pbuf_alloc(PBUF_RAW, (u16_t)(len + ETH_PAD_SIZE), PBUF_POOL);
	if (!p) {
		st.rx_dropped++;
		return;
	}
	pbuf_take_at(p, frame, (u16_t)len, ETH_PAD_SIZE);
	if (netif.input(p, &netif) != ERR_OK)
		pbuf_free(p);
	st.rx_frames++;
}

u32 rtlk_tx_pad_zlp(u8 *buf, u32 len, u32 mps)
{
	if ((RTLK_TX_HDR_LEN + len) % mps == 0) {
		memset(buf + RTLK_TX_HDR_LEN + len, 0, 4);
		len += 4;
	}
	return len;
}

static err_t link_output(struct netif *n, struct pbuf *p)
{
	u32 len, total;
	s32 r;
	(void)n;
	if (!link_up)
		return ERR_IF;
	len = p->tot_len - ETH_PAD_SIZE;
	if (len > MAX_FRAME) {
		st.tx_errors++;
		return ERR_BUF;
	}
	pbuf_copy_partial(p, tx_buf + RTLK_TX_HDR_LEN, (u16_t)len, ETH_PAD_SIZE);
	if (len < 60) {		/* Ethernet's minimum */
		memset(tx_buf + RTLK_TX_HDR_LEN + len, 0, 60 - len);
		len = 60;
	}
	total = drv->tx_header(tx_buf, len, dev.ep_out_mps);
	r = USB_WriteBlkMsg(dev.device_id, dev.ep_out, (u16)total, tx_buf);
	if (r < 0) {
		st.tx_errors++;
		st.last_error = r;
		return ERR_IF;
	}
	st.tx_frames++;
	return ERR_OK;
}

static err_t netif_setup(struct netif *n)
{
	n->name[0] = 'e';
	n->name[1] = 'n';
	n->output = etharp_output;
	n->linkoutput = link_output;
	n->mtu = 1500;
	n->hwaddr_len = ETH_HWADDR_LEN;
	memcpy(n->hwaddr, dev.mac, 6);
	n->flags = NETIF_FLAG_BROADCAST | NETIF_FLAG_ETHARP | NETIF_FLAG_ETHERNET;
	netif_set_hostname(n, "wii");
	return ERR_OK;
}

