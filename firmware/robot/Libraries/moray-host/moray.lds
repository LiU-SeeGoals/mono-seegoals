
SECTIONS
{
  my_cool_symbol = 5;

	# .moray 1 (INFO) :
	.moray :
	{
		__moray_start = .;
		
		*(.moray)

		__moray_end = .;
	}
}
INSERT AFTER .bss;

# -3 because of the header
ASSERT(__moray_end - __moray_start < 65534, ".moray section cannot contain more than 65534 bytes.");
